// The other player's state as a timeline: each state packet's ped and car kept with the moment it was valid, the moment the avatar and the
// guest's car are drawn at (a little in the past), the interpolation between two states and the contacts held until that moment.
#include "coop_internal.h"

// test switch, read once (release reads none: TestEnv)
static const bool noPastRide = TestEnv("COOP_NOPASTRIDE") != nil;	// a passenger's car is placed extrapolated (measuring)

// ---------------------------------------------------------------- the avatar drawn a moment in the past, between two received states
// Extrapolating to "now" (position + velocity x age) would overshoot every stop and turn and snap back. Each state packet's ped position,
// heading and animation set is kept with the time it was valid (remoteAtMs); the avatar shows the time a little behind the newest
// (how late states arrive, plus their spread and half the packet interval: 25-300 ms): position and
// heading interpolated, the animations those of the earlier state carried forward by the time since it. Through a car's entry and exit
// (and seated) the newest state is used: the car itself is placed at "now".
// The car the guest drives (and the cars it pushed) is drawn on the host the same way, at the same moment (CarShown): carried forward to "now"
// it would be placed ahead of the guest's state, not at all near traffic or after a hit, and each switch would jump it (a riding host shakes).
// the avatar's drawn moment (AvatarDelay: arrival lateness + EMA_DEV_W of its deviation + the packet interval EMA_INT_W, kept within
// MIN_MS..MAX_MS) and the smoothing of those averages (AV_EMA, the share of each new sample)
#define COOP_AV_EMA 0.05f
#define COOP_AV_DELAY_DEV_W 0.5f
#define COOP_AV_DELAY_INT_W 0.25f
#define COOP_AV_DELAY_MIN_MS 25.0f
#define COOP_AV_DELAY_MAX_MS 300.0f
// two states of the avatar or its car further apart than WARP_M are a warp (no blending across); a forward vector shorter than NO_MATRIX
// (squared length) is no matrix; a state is carried forward at its velocity for at most CARRY_MS
#define COOP_AV_WARP_M 10.0f
#define COOP_AV_NO_MATRIX_SQ 0.25f
#define COOP_AV_CARRY_MS 200
// how much of the newest state's speed a carried pose still has: all of it while it is carried, none a carry later. The shown pose holds
// still after COOP_AV_CARRY_MS, and a car that kept its speed was moved on by it here (SteadyPlacing) and pulled back, creeping and
// snapping over a lag spike, and rammed what it met
static float
CarriedSpeedShare(uint32 show, uint32 t)
{
	int32 late = (int32)(show - t) - COOP_AV_CARRY_MS;
	return late <= 0 ? 1.0f : Max(0.0f, 1.0f - (float)late/COOP_AV_CARRY_MS);
}
static AvState avBuf[32];
static int avNewest = -1, avCount;
static float avInterval = 33.0f, avLate = 30.0f, avLateDev = 10.0f;
// packet interval; how long after its moment a state arrives, and how much that varies (reset with the link: ClearAvatarStates)
static bool ShownStates(const AvState *&a, const AvState *&b, uint32 &show);

// the buffered states of the other player are forgotten (nothing is shown from before this moment)
void
DropAvatarStates(void)
{
	avNewest = -1;
	avCount = 0;
}

void
// link start: the last link's states (and contacts held for them) blended the avatar and the guest's car from the old world for ~200 ms
ClearAvatarStates(void)
{
	DropAvatarStates();
	// the last peer's timing starts over too
	avInterval = 33.0f;
	avLate = 30.0f;
	avLateDev = 10.0f;
	host.numContacts = 0;
}

void
PushAvatarState(const CoopPacket &p, uint32 validAt)
{
	if(avNewest >= 0){
		int32 dt = (int32)(validAt - avBuf[avNewest].t);
		if(dt <= 0) return;	// out of order or the same moment
		if(dt < 500) avInterval += (dt - avInterval)*COOP_AV_EMA;
	}
	float late = (float)(int32)(ArrivedMs() - validAt);	// when it landed, not when this frame read it (the read wait is not network jitter)
	if(late >= 0.0f && late < 1000.0f){
		avLate += (late - avLate)*COOP_AV_EMA;
		avLateDev += (Abs(late - avLate) - avLateDev)*COOP_AV_EMA;
	}
	avNewest = (avNewest + 1) % (int)ARRAY_SIZE(avBuf);
	AvState &s = avBuf[avNewest];
	s.t = validAt;
	s.pos = WireVec(p.pedPos);
	s.vel = WireVec(p.vel);
	s.heading = p.pedHeading;
	s.pedState = p.pedState;
	s.numAnims = Min((int)p.numAnims, COOP_MAX_ANIMS);
	memcpy(s.anims, p.anims, sizeof(s.anims));
	// the car the sender sits in: the guest names it as guestVeh, the host (a seat claim of its own car) as seatVeh
	s.vehId = isHost ? p.guestVeh : p.seatVeh;
	memcpy(s.vehMat, p.vehMat, sizeof(s.vehMat));
	s.vehPos = CVector(p.x, p.y, p.z);
	s.vehSp = WireVec(p.vehSpeed);
	s.vehTn = WireVec(p.vehTurn);
	memcpy(s.pushed, p.pushed, sizeof(s.pushed));
	if(avCount < (int)ARRAY_SIZE(avBuf)) avCount++;
}

int32
AvatarDelay(void)
{
	// the shown moment has a state on each side nearly always (a newer one has arrived); the full deviation and half interval would buy
	// 30-40 ms of delay for the rare frame that now extrapolates a little (CarShown/AvatarAt carry on from the newest)
	// a lossy link: one packet interval more, so a single lost state still leaves one on each side of the shown moment (no carry, then a
	// correction)
	float lossCover = LinkLossy() ? avInterval : 0.0f;
	return (int32)Clamp(avLate + avLateDev*COOP_AV_DELAY_DEV_W + avInterval*COOP_AV_DELAY_INT_W + lossCover, COOP_AV_DELAY_MIN_MS,
		COOP_AV_DELAY_MAX_MS);
}

// where the avatar is at the shown moment, and the state whose anims it plays (with their age); false: nothing buffered, or not wanted
// the two states around the shown moment (a: the newest at or before it, b: the one after it, nil when none has arrived yet)
// The shown moment advances with the frame clock and drifts toward now - AvatarDelay() by a millisecond a frame at most (a jump over
// 100 ms snaps): AvatarDelay is re-estimated from every packet's lateness, and under 40 ms of jitter it would move the sample point 2-3 ms
// between frames, 6 cm at 20 m/s on anything drawn between two states (the guest's car on the host, a passenger's car; the avatar walks
// too slowly to show it). Snapshot interpolation's render time is a steady clock, not an arrival statistic.
uint32
ShownMs(void)
{
	// (process-wide: it starts over by itself after a second unused or 100 ms off its target)
	static double clock;
	static uint32 last;
	uint32 now = NowMs();
	double target = (double)now - AvatarDelay();
	if(CoopLongAgo(now, last, 1000)) clock = target;
	else{
		clock += (double)(now - last);
		double err = target - clock;
		if(err > 100.0 || err < -100.0) clock = target;
		else clock += Clamp(err*0.1, -1.0, 1.0);
	}
	last = now;
	return (uint32)clock;
}

// A passenger's car and the mirror cars are drawn exactly between two received states at the shown moment, as the avatar is, instead of
// extrapolated to now and corrected (PlaceFromState, the glide): an impact on the host's car (a cop ramming it) would make the extrapolated
// target jump several metres and the passenger's car snap there and back. COOP_NOPASTRIDE=1 restores the extrapolated placing (measuring)
bool
PassengerRiding(void)
{
	if(isHost || !guest.guestActive || noPastRide || !FindPlayerPed() || !FindPlayerPed()->bInVehicle) return false;
	CVehicle *v = FindPlayerVehicle();
	if(!v || v->pDriver == FindPlayerPed()) return false;
	MirrorVeh *m = FindMirrorVeh(v);
	return m && m->hostDrives;
}

// guest, riding along: the host's car between two received states at the shown moment
bool
HostCarShown(CMatrix &m, CVector &sp, CVector &tn)
{
	const AvState *a, *b;
	uint32 show;
	if(!ShownStates(a, b, show)) return false;
	if(a->vehId < 0 || CVector(a->vehMat[3], a->vehMat[4], a->vehMat[5]).MagnitudeSqr() < COOP_AV_NO_MATRIX_SQ) return false;
	if(b
		&& (b->vehId < 0 || (b->vehPos - a->vehPos).Magnitude() > COOP_AV_WARP_M
			|| CVector(b->vehMat[3], b->vehMat[4], b->vehMat[5]).MagnitudeSqr() < COOP_AV_NO_MATRIX_SQ))
		b = nil;
	if(b){
		float f = Clamp((float)(int32)(show - a->t) / (float)Max(1, (int32)(b->t - a->t)), 0.0f, 1.0f);
		LerpMatrix(m, a->vehMat, b->vehMat, f);
		m.GetPosition() = a->vehPos + (b->vehPos - a->vehPos)*f;
		sp = a->vehSp + (b->vehSp - a->vehSp)*f;
		tn = a->vehTn + (b->vehTn - a->vehTn)*f;
	}else{
		float steps = Min(COOP_AV_CARRY_MS, Max(0, (int32)(show - a->t)))/COOP_STEP_MS;
		LerpMatrix(m, a->vehMat, a->vehMat, 0.0f);
		CVector w = a->vehTn*steps;	// turned on by its turn speed, as CarShown does
		TurnMatrix(m, w);
		m.GetPosition() = a->vehPos + a->vehSp*steps;
		sp = a->vehSp*CarriedSpeedShare(show, a->t);
		tn = a->vehTn*CarriedSpeedShare(show, a->t);
	}
	return true;
}

static bool
ShownStates(const AvState *&a, const AvState *&b, uint32 &show)
{
	a = b = nil;
	if(avCount < 2 || avNewest < 0) return false;
	show = ShownMs();
	for(int k = 0; k < avCount; k++){
		const AvState *s = &avBuf[(avNewest - k + (int)ARRAY_SIZE(avBuf)) % (int)ARRAY_SIZE(avBuf)];
		if((int32)(s->t - show) <= 0){
			a = s;
			break;
		}
		b = s;
	}
	// all newer than the shown moment (just started): the oldest
	if(!a){
		a = b;
		b = nil;
	}
	return a != nil;
}

// ---------------------------------------------------------------- the guest's car's contacts, at the moment they are shown here
// The guest decides what its car hits (GuestRanOver, the dents in CCoop::Process): the events arrive one way trip after the contact, and the
// copy of the guest's car here is drawn 150-250 ms in the past (CarShown), so applied on arrival the ped fell and the car dented about that
// long before the copy got there (2-4 m early at 15 m/s). Each contact is held until the shown moment reaches the event's own time (atMs on
// the guest's clock + peerClockOffset), then applied with the copy where the guest's car was: the fall and the dent where the car is.
void
HoldContact(const EvContact &c, uint32 atMs)
{
	if(host.numContacts == (int)ARRAY_SIZE(host.contacts)){
		printf("[COOP] contacts held too long: the oldest applied now\n");
		ApplyContacts();
		if(host.numContacts == (int)ARRAY_SIZE(host.contacts)){
			memmove(host.contacts, host.contacts + 1, (host.numContacts - 1)*sizeof(host.contacts[0]));
			host.numContacts--;
		}
	}
	host.contacts[host.numContacts].c = c;
	host.contacts[host.numContacts].atLocal = atMs + peerClockOffset;
	host.contacts[host.numContacts].arrived = NowMs();
	host.contacts[host.numContacts].oldLife = host.oldLifeEvent;	// applied later: the event's life goes with it
	// the car it happened in (applied with whatever car the guest had by then: none if it got out meanwhile, another after a switch)
	host.contacts[host.numContacts].veh = host.guestCurVeh;
	host.numContacts++;
}

// Host: the guest's car gc ran ped c.target over on the guest's screen: the engine's own run-over here by the copy, as the stand-in.
static void
ApplyPedContact(const EvContact &c, int32 lateMs, CVehicle *gc)
{
	CPed *p = SafePedAt(c.target);
	if(!p || !gc || p->IsPlayer() || p == proxy) return;
	// one still walking to the car is let off only when it comes along as a passenger: an attacker on its way to drag the guest out is run over
	// (let off as well, it walked through the car: the guest's copy lets the car pass, waiting for the fall)
	bool walksAsPassenger = p->m_nPedState == COOP_PED_SEEK_CAR && p->m_objective == OBJECTIVE_ENTER_CAR_AS_PASSENGER;
	if(p->bInVehicle
		|| (p->m_pMyVehicle == gc && (p->m_nPedState == COOP_PED_ENTER_CAR || p->m_nPedState == COOP_PED_CARJACK || walksAsPassenger))){
		// it has got in (or is getting in) by now: a taxi fare climbing in as the guest drives off would be knocked down inside the seat, sit there
		// in PED_GETUP for good, never obey the script's leave-car, and the taxi script would hold the guest's controls
		printf("[COOP] guest's car ran over ped %d: not applied, it is %s that car (state %d)\n",
			c.target, p->bInVehicle ? "in" : "getting into", p->m_nPedState);
		return;
	}
	float dist = (p->GetPosition() - gc->GetPosition()).Magnitude();
	// dead at the wheel or busted: the car still hits it, nobody's crime (GuestCrime declines the avatar's too)
	bool asGuest = !GuestOutOfPlay();
	host.applyingHit = asGuest;
	if(asGuest) PlayerPush(host.sensor, PS_PED);
	p->KillPedWithCar(gc, c.impulse);
	if(asGuest) PlayerPop();
	host.applyingHit = false;
	// always on
	printf("[COOP] guest's car ran over ped %d: health %.0f, state %d (the copy %.1f m from it, %d ms after the guest's moment)\n",
		c.target, p->m_fHealth, p->m_nPedState, dist, lateMs);
}

// Host: car v hit by the guest's car gc: a star for the guest when it was a police car rammed (the rule below).
static void
RamStarForGuest(const EvContact &c, CVehicle *v, CVehicle *gc)
{
	// ramming a police car is a star (CAutomobile::VehicleDamage: a law car someone drives, the rammer faster and moving, impulse over 25). Here its
	// damager is the copy of the guest's car, never FindPlayerVehicle(), and a car the guest owns takes no damage here at all: the guest never got it.
	// A car the guest owns stands abandoned here while its driver drives it on the guest
	float gs = gc->m_vecMoveSpeed.Magnitude();
	// a car the guest owns comes here already knocked by the guest's crash: its speed is after the hit
	if(v->bIsLawEnforcer && c.impulse > 25.0f && host.sensor && !GuestOutOfPlay() && (FindOwnedVeh(v) || v->GetStatus() != STATUS_ABANDONED)
		&& (FindOwnedVeh(v) || gs >= v->m_vecMoveSpeed.Magnitude()) && gs > 0.1f){
		host.sensor->SetWantedLevelNoDrop(1);
		// always on
		printf("[COOP] police car %d rammed by the guest's car (impulse %.0f%s): the guest's wanted level at least 1\n",
			c.target, c.impulse, FindOwnedVeh(v) ? ", owned by the guest" : "");
	}else if(v->bIsLawEnforcer)
		// always on
		printf("[COOP] police car %d hit by the guest's car, no star: impulse %.0f, sensor %d, out of play %d, owned %d, status %d, speeds %.2f vs %.2f\n",
			c.target,
			c.impulse,
			host.sensor != nil,
			GuestOutOfPlay(),
			FindOwnedVeh(v) != nil,
			v->GetStatus(),
			gs,
			v->m_vecMoveSpeed.Magnitude());
}

// Host: the guest's car gc hit car c.target on the guest's screen: that car's dent here, and a star when it is a police car.
static void
ApplyCarContact(const EvContact &c, int32 lateMs, CVehicle *gc)
{
	CVehicle *v = SafeVehAt(c.target);
	CPed *hp = CCoop::RealHostPed();
	// never the host's own car or the guest's
	if(!v || !gc || CCoop::IsGuestCar(v) || (hp && hp->bInVehicle && hp->m_pMyVehicle == v) || v->GetStatus() == STATUS_WRECKED) return;
	// a police car (or one ramming the guest) crashes into the copy here (SkipCarCrash): that crash dents it already, and the guest's dent too
	// would take it twice
	bool ownCrash = CCoop::ChasingCar(v) && !FindOwnedVeh(v);
	// its damage on this car at its next step (VehicleDamage, as a crash here would); the engine's record registers the reference (a garage
	// or script deleting the guest's car before the next step left it dangling)
	if(!ownCrash && c.impulse > v->m_fDamageImpulse)
		v->SetDamagedPieceRecord(c.piece, c.impulse, gc, WireVec(c.normal));
	// always on
	printf("[COOP] car %d: the guest's car hit it, impulse %.0f (the copy %.1f m from it, %d ms after the guest's moment)%s\n",
		c.target, c.impulse, (v->GetPosition() - gc->GetPosition()).Magnitude(), lateMs,
		ownCrash ? ": no dent, its crash with the copy here is its damage" : "");
	RamStarForGuest(c, v, gc);
}

static void
ApplyContact(const EvContact &c, int32 lateMs, int32 veh)
{
	CVehicle *gc = veh >= 0 ? CPools::GetVehicle(veh) : nil;
	// the guest's car ran this ped over on the guest's screen: the engine's own run-over here, by the copy of that car, as the stand-in
	// (the crime and the kill are the guest's)
	if(c.isPed) ApplyPedContact(c, lateMs, gc);
	else ApplyCarContact(c, lateMs, gc);
}

void
ApplyContacts(void)
{
	if(!host.numContacts) return;
	const AvState *a, *b;
	uint32 show;
	bool haveShow = isHost && coopState == COOP_LINKED && host.guestCurVeh >= 0 && ShownStates(a, b, show);
	int kept = 0;
	for(int i = 0; i < host.numContacts; i++){
		int32 late = haveShow ? (int32)(show - host.contacts[i].atLocal) : 0;
		// not shown there yet (a second at most: the guest got out, or its car is placed from the newest state)
		if(haveShow && late < 0 && (host.contacts[i].arrived && (int32)(NowMs() - host.contacts[i].arrived) < 1000)){
			host.contacts[kept++] = host.contacts[i];
			continue;
		}
		host.oldLifeEvent = host.contacts[i].oldLife;
		ApplyContact(host.contacts[i].c, late, host.contacts[i].veh);
		host.oldLifeEvent = false;
	}
	host.numContacts = kept;
}

bool
AvatarAt(CVector &pos, float &heading, const AvState **animState, int32 &animAge)
{
	const AvState *a, *b;
	uint32 show;
	if(!ShownStates(a, b, show)) return false;
	// a warp: no gliding across
	if(b && (b->pos - a->pos).Magnitude() > COOP_AV_WARP_M){
		a = b;
		b = nil;
	}
	if(b){
		float f = Clamp((float)(int32)(show - a->t) / (float)Max(1, (int32)(b->t - a->t)), 0.0f, 1.0f);
		pos = a->pos + (b->pos - a->pos)*f;
		float dh = CGeneral::LimitRadianAngle(b->heading - a->heading);
		heading = CGeneral::LimitRadianAngle(a->heading + dh*f);
	}else{	// nothing newer arrived in time (a lost packet): carried on a little from the newest
		int32 over = Min(COOP_AV_CARRY_MS, Max(0, (int32)(show - a->t)));
		pos = a->pos + a->vel*(over/COOP_STEP_MS);
		heading = a->heading;
	}
	*animState = a;
	animAge = Max(0, (int32)(show - a->t));
	return true;
}

// The wire's nine floats (right, forward, up) as a matrix's orientation; its position is not touched
void
SetMatrix9(CMatrix &m, const float *mat)
{
	m.GetRight() = WireVec(mat);
	m.GetForward() = WireVec(mat + 3);
	m.GetUp() = WireVec(mat + 6);
}

// A matrix's orientation as the wire's nine floats (right, forward, up)
void
PackMatrix9(float *mat, CMatrix &m)
{
	memcpy(&mat[0], &m.GetRight(), 12);
	memcpy(&mat[3], &m.GetForward(), 12);
	memcpy(&mat[6], &m.GetUp(), 12);
}

// A matrix from a forward and an up that are neither unit length nor square to each other: forward kept, up made square to it
void
Orthonormalise(CMatrix &m, CVector f, CVector u)
{
	f.Normalise();
	CVector r = CrossProduct(f, u);
	r.Normalise();
	u = CrossProduct(r, f);
	m.GetRight() = r;
	m.GetForward() = f;
	m.GetUp() = u;
}

// The matrix turned on by a turn speed over some steps (w = turn speed x steps)
void
TurnMatrix(CMatrix &m, const CVector &w)
{
	Orthonormalise(m, m.GetForward() + CrossProduct(w, m.GetForward()), m.GetUp() + CrossProduct(w, m.GetUp()));
}

void
LerpMatrix(CMatrix &m, const float *ma, const float *mb, float f)
{
	CVector fa(ma[3], ma[4], ma[5]), ua(ma[6], ma[7], ma[8]), fb(mb[3], mb[4], mb[5]), ub(mb[6], mb[7], mb[8]);
	CVector fw = fa + (fb - fa)*f, up = ua + (ub - ua)*f;
	// spun or rolled between two states: no lerp across
	if(DotProduct(fa, fb) < 0.3f || DotProduct(ua, ub) < 0.3f){
		fw = f < 0.5f ? fa : fb;
		up = f < 0.5f ? ua : ub;
	}
	Orthonormalise(m, fw, up);
}

// host: the guest's car (id1 0) or a car it pushed (id1 = handle + 1) at the shown moment; false: not in the states
bool
CarShown(int32 id1, CMatrix &m, CVector &sp, CVector &tn, const CoopPushed **ent, int32 veh)
{
	if(veh == -2) veh = remote.guestVeh;
	const AvState *a, *b;
	uint32 show;
	if(!ShownStates(a, b, show)) return false;
	const float *ma, *mb = nil;
	CVector pa(0.0f, 0.0f, 0.0f), pb = pa, sa = pa, sb = pa, ta = pa, tb = pa;
	// just sat down: the shown moment is still on foot
	if(!id1 && (a->vehId < 0 || a->vehId != veh)){
		if(!b || b->vehId != veh) return false;
		a = b;
		b = nil;
	}
	if(b && b->vehId != a->vehId) b = nil;
	if(!id1){
		ma = a->vehMat;
		pa = a->vehPos;
		sa = a->vehSp;
		ta = a->vehTn;
	}
	else{
		int k = 0;
		while(k < COOP_MAX_PUSHED && a->pushed[k].id1 != id1) k++;
		if(k == COOP_MAX_PUSHED) return false;
		if(ent) *ent = &a->pushed[k];
		ma = a->pushed[k].mat;
		pa = WireVec(a->pushed[k].pos);
		sa = WireVec(a->pushed[k].sp);
		ta = WireVec(a->pushed[k].tn);
	}
	if(CVector(ma[3], ma[4], ma[5]).MagnitudeSqr() < COOP_AV_NO_MATRIX_SQ) return false;	// no matrix in that state
	if(b){
		if(!id1){
			mb = b->vehMat;
			pb = b->vehPos;
			sb = b->vehSp;
			tb = b->vehTn;
		}
		else for(int k = 0; k < COOP_MAX_PUSHED; k++)
			if(b->pushed[k].id1 == id1){
				mb = b->pushed[k].mat;
				pb = WireVec(b->pushed[k].pos);
				sb = WireVec(b->pushed[k].sp);
				tb = WireVec(b->pushed[k].tn);
			}
		// a warp: no gliding across
		if(mb && ((pb - pa).Magnitude() > COOP_AV_WARP_M || CVector(mb[3], mb[4], mb[5]).MagnitudeSqr() < COOP_AV_NO_MATRIX_SQ)) mb = nil;
	}
	if(mb){
		float f = Clamp((float)(int32)(show - a->t) / (float)Max(1, (int32)(b->t - a->t)), 0.0f, 1.0f);
		LerpMatrix(m, ma, mb, f);
		m.GetPosition() = pa + (pb - pa)*f;
		sp = sa + (sb - sa)*f;
		tn = ta + (tb - ta)*f;
	}else{	// nothing newer arrived in time (a lost packet): carried on a little from the newest
		float steps = Min(COOP_AV_CARRY_MS, Max(0, (int32)(show - a->t)))/COOP_STEP_MS;
		LerpMatrix(m, ma, ma, 0.0f);
		if(ta.MagnitudeSqr() > 0.0f){	// turned on by its turn speed, as PlaceFromState does
			CVector w = ta*steps;
			TurnMatrix(m, w);
		}
		m.GetPosition() = pa + sa*steps;
		sp = sa*CarriedSpeedShare(show, a->t);
		tn = ta*CarriedSpeedShare(show, a->t);
	}
	return true;
}
