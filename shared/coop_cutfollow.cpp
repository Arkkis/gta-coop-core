// The other player in a story cutscene. The scene's own player object (the lead, CCoop::CutsceneLead) is one player; the follower is the
// other, a cutscene object this game makes for itself once the scene runs. Nothing else sees it: no script handle, no list, no packet
// (a cutscene object is never synced), and the engine frees it with the scene's data. The scene is planned whole at its start, as a
// director would: every actor's path is read from its anim and the camera's from its splines, the shots are where the camera jumps, and
// each shot gets one thing to do: stand on one mark, walk beside the lead, or stay out of it. It changes only at a cut, so no shot shows
// it fidget, and both games read the same data and plan alike.
#include "coop_internal.h"

#define COOP_CUT_WALK 1.4f	// the walk's and the run's own pace (m/s): the anims play at the speed moved
#define COOP_CUT_RUN 4.6f
#define COOP_CUT_SEATED 1.3f	// a body's head over its feet below this: it sits or lies
#define COOP_CUT_SIT_DROP 0.3f	// an actor's root this far under its usual height: it sits there
#define COOP_CUT_HIP 1.0f	// an actor's root over its feet when it could not be measured standing
#define COOP_CUT_TOE 0.04f	// the lowest bone over the floor
#define COOP_CUT_DEPTH 2.0f	// floors probed this far below the one stood on: none, no floor there
#define COOP_CUT_STEP 0.35f	// a floor within this of the one stood on: a stair's rise; a seat (0.45) or a desk's top is no floor
#define COOP_CUT_PROBE 0.4f	// floors probed from this over a step: under a desk's top, so the floor under the desk is found
#define COOP_CUT_TURN_WALK 3.0f	// rad/s at most, eased
#define COOP_CUT_TURN_STAND 1.6f
#define COOP_CUT_IDLE_MIN 6.0f	// s between idle variations: 6 to 12
#define COOP_CUT_PROP 6.0f	// a prop bigger than this is the set (its sphere is no obstacle)
#define COOP_CUT_BODY 0.3f	// a body's room from a prop's box
#define COOP_CUT_ACTORS 24
#define COOP_CUT_DRY 0.3f	// the sea this far under a floor at least: a floor lower is in the water
#define COOP_CUT_CRUMB 0.5f	// known floor kept this far apart
#define COOP_CUT_RATE 0.1f	// s between samples of the scene
#define COOP_CUT_CUT_DT 0.075f	// camera keys this close in time: the engine jumps from one to the next, a cut
#define COOP_CUT_CUT_MERGE 0.2f	// cuts this close are one
#define COOP_CUT_ROOM 0.75f	// a mark this far from every actor at every moment of its shot
#define COOP_CUT_REACH 1.0f	// a mark this near where an actor stood shares its floor
#define COOP_CUT_LENS 1.2f	// from the camera at least (nearer, the size term keeps it off unless nothing else is seen)
#define COOP_CUT_SIGHT 0.7f	// off every line from the camera to an actor
#define COOP_CUT_TALK 4.0f	// actors this near the lead are in its talk: kept in view, not stood between
#define COOP_CUT_NEAR 1.2f	// from the lead's middle in the shot: liked between these, best at the third; a small room may need it
#define COOP_CUT_FAR 2.5f	// nearer or further (to the most), at a cost
#define COOP_CUT_LIKE 1.8f
#define COOP_CUT_MOST 6.0f	// a ring's mark at most this far; where an actor stood, the further one
#define COOP_CUT_KNOWN_MOST 8.0f
#define COOP_CUT_WALK_MOST 0.8f	// a walk beside the lead kept up this much of its shot will do
#define COOP_CUT_TRAVEL 3.0f	// the lead moves this far in a shot: walked with
#define COOP_CUT_CLOSE 1.5f	// the frame this narrow (m) where the camera looks: a close-up, nobody else in it
#define COOP_CUT_SIDE 1.0f	// walking: this far to the lead's side and half that behind
#define COOP_CUT_TANGENT 5	// samples either side: the lead's way at a moment
#define COOP_CUT_HEAD 50.0f	// deg: the head turned at most this far off the body, at most this fast
#define COOP_CUT_HEAD_RATE 90.0f
#define COOP_CUT_AIM 0.6f	// rad: the actors' middle moved this far round it before it turns again
#define COOP_CUT_EDGE 0.85f	// a chest inside this much of the frame (from its middle to its edge): seen whole enough
#define COOP_CUT_THIRD 0.2f	// off the frame's middle at least: a side of the frame, the lead keeps the middle
#define COOP_CUT_CHEST 1.1f	// a standing body's chest over its feet
#define COOP_CUT_SEEN 8.0f	// the cost of a shot spent out of the frame: over any distance's
#define COOP_CUT_ASPECT 0.75f	// the frame's height over its width
#define COOP_CUT_RINGS 16	// marks round the lead on each ring

static bool
IsPedObject(CObject *o)
{
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(o->GetModelIndex());
	return mi && mi->GetModelType() == MITYPE_PED;
}
static bool
InScene(CObject *o, int32 ref)	// alive and one of the scene's objects
{
	if(!o || !ObjAlive(o, ref)) return false;
	for(int i = 0; i < (int)CCutsceneMgr::ms_numCutsceneObjs; i++)
		if(CCutsceneMgr::ms_pCutsceneObjects[i] == o) return true;
	return false;
}

// both: a cutscene object made for the script. The first player object of the scene leads (the script's MI_PLAYER, whatever this game
// dressed it in, or the hero in an outfit of his: VC's CSPLAY)
void
CCoop::CutsceneLead(CObject *o, int model, bool byGuest)
{
	CutFollow &f = coopLink.cutFollow;
	if(!o || !IsPedObject(o) || (f.lead && InScene(f.lead, f.leadRef))) return;
	if(model != COOP_MODEL_PLAYER && !GameIsHeroOutfit(CModelInfo::GetModelInfo(o->GetModelIndex())->GetModelName())) return;
	if(f.follow && InScene(f.follow, f.followRef)) f.follow->bIsVisible = false;	// a scene's follower left over (not freed yet)
	memset(&f, 0, sizeof(f));
	f.lead = o;
	f.leadRef = CPools::GetObjectRef(o);
	f.leadByGuest = byGuest;
}
// both: a cutscene object put on a vehicle (the host's script, the guest's replay of it): the lead rides, the follower hides
void
CCoop::CutsceneObjectAttached(CObject *o)
{
	CutFollow &f = coopLink.cutFollow;
	if(o && o == f.lead) f.leadAttached = true;
}

// where the scene plays, while it has a lead: the collision streams round the player alone, and a scene away from the player (The Party's
// office) had no floor or walls for the follower to stand on and test against; Vice City's collision load takes this as its second place
bool
CCoop::CutsceneLeadAt(CVector *pos)
{
	CutFollow &f = coopLink.cutFollow;
	if(!f.lead || !InScene(f.lead, f.leadRef)) return false;
	*pos = f.haveLeadSeen ? f.leadSeen : f.lead->GetPosition();	// its place is where the scene starts, its bones where it is
	return true;
}

static void
Hide(CutFollow &f, const char *why)
{
	if(f.follow) f.follow->bIsVisible = false;
	f.hidden = true;
	if(f.hideWhy == why) return;
	f.hideWhy = why;
	printf("[COOP] cutscene follower hidden: %s\n", why);
}
// a link reset forgets the follower: it goes out of sight first (the engine frees it with the scene)
void
CutsceneFollowerDrop(void)
{
	CutFollow &f = coopLink.cutFollow;
	if(f.follow && InScene(f.follow, f.followRef)) f.follow->bIsVisible = false;
}

// a body standing on `feet` to a prop's model box (the prop's own turn): the nearest of knee, waist and head, 0 inside it
static float
PropGap(CObject *o, const CVector &feet)
{
	const auto &bb = o->GetColModel()->boundingBox;
	CVector at = o->GetPosition();
	float gap = 99.0f;
	for(float h : { 0.4f, 0.9f, 1.6f }){
		CVector d = feet + CVector(0.0f, 0.0f, h) - at;
		CVector l(DotProduct(d, o->GetRight()), DotProduct(d, o->GetForward()), DotProduct(d, o->GetUp()));
		CVector out(Max(0.0f, Max(bb.min.x - l.x, l.x - bb.max.x)), Max(0.0f, Max(bb.min.y - l.y, l.y - bb.max.y)),
			Max(0.0f, Max(bb.min.z - l.z, l.z - bb.max.z)));
		gap = Min(gap, out.Magnitude());
	}
	return gap;
}
static float
Flat(const CVector &a, const CVector &b)
{
	return CVector2D(a.x - b.x, a.y - b.y).Magnitude();
}
// the floor under (x, y), probed down from `top`: true with its height within `range` of `near`
static bool
FloorAt(float x, float y, float top, float near, float range, float &z)
{
	CColPoint cp;
	CEntity *hit = nil;
	CVector from(x, y, top);
	if(CWorld::ProcessVerticalLine(from, near - COOP_CUT_DEPTH, cp, hit, true, true, false, true, false, false, nil)) z = cp.point.z;
	else{
		bool found = false;
		z = CWorld::FindGroundZFor3DCoord(x, y, top, &found);
		if(!found) return false;
	}
	return Abs(z - near) < range;
}
// a body's way from a to b (floors) is clear at the knee and the chest: walls, cars, objects, fences
static bool
WayClear(const CVector &a, const CVector &b)
{
	for(float h : { 0.5f, 1.2f }){
		CVector p(a.x, a.y, a.z + h), q(b.x, b.y, b.z + h);
		if(!CWorld::GetIsLineOfSightClear(p, q, true, true, false, true, true, false, false)) return false;
	}
	return true;
}
static float
HeadingTo(const CVector &from, const CVector &to)
{
	return Atan2(-(to.x - from.x), to.y - from.y);
}
// turned toward `want`, eased (most of the way in a third of a second) and never faster than `most` rad/s
static void
Turn(CutFollow &f, float want, float most, float dt)
{
	float d = CGeneral::LimitRadianAngle(want - f.heading);
	f.heading = CGeneral::LimitRadianAngle(f.heading + Clamp(d*Min(1.0f, 3.0f*dt), -most*dt, most*dt));
}

// the follower stands idle: its feet below its origin, measured once
static void
Calibrate(CutFollow &f)
{
	CoopBodyPose p;
	if(!GameBodyPose(f.follow, &p)) return;
	float drop = f.follow->GetPosition().z - (p.feetZ - COOP_CUT_TOE);
	if(drop > 0.3f && drop < 2.0f) f.footOffset = drop;
	f.calibrated = true;
}

static bool
MakeFollower(CutFollow &f)
{
	if(f.tried) return false;
	f.tried = true;
	int m = CutsceneFollowerModel(f.leadByGuest);
	if(m < 0 || (int)CCutsceneMgr::ms_numCutsceneObjs >= 50){
		printf("[COOP] cutscene follower not made: %s\n", m < 0 ? "the other player's model did not load" : "the scene is full");
		return false;
	}
	CCutsceneObject *o = CCutsceneMgr::CreateCutsceneObject(m);
	if(!o || !o->m_rwObject || RwObjectGetType(o->m_rwObject) != rpCLUMP) return false;
	o->bIsVisible = false;
	f.heading = 0.0f;
	f.footOffset = 1.0f;
	f.pos = f.lead->GetPosition();
	o->GetMatrix().SetRotateZOnly(f.heading);
	o->GetMatrix().GetPosition() = f.pos;
	CWorld::Add(o);
	CAnimManager::AddAnimation((RpClump*)o->m_rwObject, COOP_ANIMGRP_STD, COOP_ANIM_IDLE);
	f.follow = o;
	f.followRef = CPools::GetObjectRef(o);
	f.hidden = true;
	if(!f.saidMade){
		f.saidMade = true;
		printf("[COOP] cutscene follower made: model %d (%s) behind the %s's player object (model %d)\n", m,
			CModelInfo::GetModelInfo(m)->GetModelName(), CCoop::CutsceneLeadIsGuest(f.leadByGuest) ? "guest" : "host",
			f.lead->GetModelIndex());
	}
	return true;
}

static void
SetGait(CutFollow &f, int gait, float speed)
{
	static const int anims[3] = { COOP_ANIM_IDLE, COOP_ANIM_WALK, COOP_ANIM_RUN };
	RpClump *clump = (RpClump*)f.follow->m_rwObject;
	if(gait != f.gait) CAnimManager::BlendAnimation(clump, COOP_ANIMGRP_STD, (AnimationId)anims[gait], 3.0f);
	f.gait = gait;
	CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation(clump, anims[gait]);
	if(a) a->speed = gait == 0 ? 1.0f : Clamp(speed/(gait == 2 ? COOP_CUT_RUN : COOP_CUT_WALK), 0.5f, 1.4f);
}

static void
Apply(CutFollow &f)
{
	CObject *o = f.follow;
	o->GetMatrix().SetRotateZOnly(f.heading);
	o->GetMatrix().GetPosition() = f.pos;
	o->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);	// the anim's root motion the next step would add: the follower goes where it is put
	o->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
	o->GetMatrix().UpdateRW();
	o->UpdateRwFrame();
	o->bIsVisible = true;
	if(f.hidden || f.hideWhy) printf("[COOP] cutscene follower shown at %.1f %.1f %.1f\n", f.pos.x, f.pos.y, f.pos.z - f.footOffset);
	f.hidden = false;
	f.hideWhy = nil;
}

static void
FadeIdle(CutFollow &f)
{
	if(!f.idleAnim) return;
	CAnimBlendAssociation *a = RpAnimBlendClumpGetAssociation((RpClump*)f.follow->m_rwObject, f.idleAnim - 1);
	if(a){
		a->blendDelta = -1.5f;
		a->flags |= ASSOC_DELETEFADEDOUT;
	}
	f.idleAnim = 0;
}
// standing, now and then a person's small move over the idle (a look either way, a scratch, a chat's hands), faded in and out slowly;
// the same ones in the same order on both games
static void
Idles(CutFollow &f)
{
	static const int moves[5] = { -1, COOP_ANIM_ROADCROSS, COOP_ANIM_XPRESS_SCRATCH, -1, COOP_ANIM_CHAT };
	if(f.gait){
		FadeIdle(f);
		f.idleAt = Max(f.idleAt, f.clock + 3.0f);
		return;
	}
	if(f.idleAnim && f.clock >= f.idleTill) FadeIdle(f);
	if(f.idleAnim || f.clock < f.idleAt) return;
	int k = moves[f.idles % ARRAY_SIZE(moves)];
	f.idles++;
	f.idleAt = f.clock + COOP_CUT_IDLE_MIN + (float)(f.idles*5 % 7);
	if(k < 0) return;
	CAnimBlendAssociation *a = CAnimManager::BlendAnimation((RpClump*)f.follow->m_rwObject, COOP_ANIMGRP_STD, (AnimationId)k, 1.5f);
	if(a && !(a->flags & ASSOC_REPEAT)) a->SetCurrentTime(0.0f);
	f.idleAnim = k + 1;
	f.idleTill = f.clock + 2.5f + (float)(f.idles % 3);
}


// a known floor (where an actor stood) within reach of `at` and a step of `near`: its height
static bool
NearKnown(const CutFollow &f, const CVector &at, float near, float &z)
{
	float best = COOP_CUT_REACH;
	for(int k = 0; k < f.knownN; k++){
		float d = Flat(f.known[k], at);
		if(d >= best || Abs(f.known[k].z - near) > COOP_CUT_STEP) continue;
		best = d;
		z = f.known[k].z;
	}
	return best < COOP_CUT_REACH;
}
// a body can stand at `at` (near its height): the collision's floor, else where an actor stood (a set the collision lacks: a yacht's deck,
// The Party's office), never over the water; at.z becomes the floor's height. solid: the collision's
static bool
Ground(const CutFollow &f, CVector &at, bool *solid)
{
	float z = at.z, water;
	bool hard = FloorAt(at.x, at.y, at.z + COOP_CUT_STEP + COOP_CUT_PROBE, at.z, COOP_CUT_STEP, z);
	if(!hard && !NearKnown(f, at, at.z, z)) return false;
	if(CWaterLevel::GetWaterLevelNoWaves(at.x, at.y, z, &water) && water > z - COOP_CUT_DRY) return false;
	at.z = z;
	if(solid) *solid = hard;
	return true;
}

// one key of a root track: its time after the key before and the root's place in its clump. Packed keys are 16-bit (VC's cutscenes)
static void
KeyAt(const CAnimBlendSequence *s, bool packed, int k, float &dt, CVector &trans)
{
	if(packed){
		const int16 *kf = (const int16 *)s->keyFramesCompressed + 8*k;
		dt = kf[4]/60.0f;
		trans = CVector(kf[5], kf[6], kf[7])*COOP_ANIM_TRANS_SCALE;
		return;
	}
	const float *kf = (const float *)s->keyFrames + 8*k;
	dt = kf[4];
	trans = CVector(kf[5], kf[6], kf[7]);
}
// the root track of a clump's scene anim (its first track that moves); nil none
static const CAnimBlendSequence *
RootTrack(RpClump *clump, bool &packed, float &now, float &length)
{
	CAnimBlendAssociation *a = RpAnimBlendClumpGetFirstAssociation(clump);
	CAnimBlendHierarchy *h = a ? a->hierarchy : nil;
	if(!h || !h->sequences) return nil;
	for(int i = 0; i < h->numSequences; i++){
		const CAnimBlendSequence *s = &h->sequences[i];
		if(!(s->type & 2) || s->numFrames < 1) continue;
		packed = !(!h->compressed && s->keyFrames);
		if(packed ? !s->keyFramesCompressed : !s->keyFrames) continue;
		now = a->currentTime;
		length = h->totalLength;
		return s;
	}
	return nil;
}
// a track's root at every sample (in its clump), its last key held after its end
static void
SampleTrack(const CAnimBlendSequence *s, bool packed, int n, CVector *out)
{
	int keys = s->numFrames, k = 1;
	float dt, tPrev = 0.0f, tNext = 0.0f;
	CVector prev, next;
	KeyAt(s, packed, 0, dt, prev);
	next = prev;
	if(k < keys){
		KeyAt(s, packed, k, dt, next);
		tNext = dt;
	}
	for(int i = 0; i < n; i++){
		float t = i*COOP_CUT_RATE;
		while(k < keys && tNext < t){
			tPrev = tNext;
			prev = next;
			if(++k < keys){
				KeyAt(s, packed, k, dt, next);
				tNext = tPrev + dt;
			}
		}
		float u = k < keys && tNext > tPrev ? Clamp((t - tPrev)/(tNext - tPrev), 0.0f, 1.0f) : 0.0f;
		out[i] = k < keys ? prev + (next - prev)*u : prev;
	}
}
static int
CompareFloat(const void *a, const void *b)
{
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}
// an actor's floor over the whole scene: its root track put where its bones are now, less its hip's height; where its root is well under
// a hip's height over the floor under it, it sits (the collision's floor; none there: under its usual height, so a stair is no seat)
static bool
PlanTrack(CutPlan &p, CObject *o)
{
	static_assert(COOP_CUT_SAMPLES <= 1200, "the stack buffers below");
	CVector root[COOP_CUT_SAMPLES];
	float zs[COOP_CUT_SAMPLES];
	bool packed;
	float now, length;
	CoopBodyPose live;
	const CAnimBlendSequence *s = RootTrack((RpClump*)o->m_rwObject, packed, now, length);
	if(!s || p.tracks >= COOP_CUT_TRACKS || !GameBodyPose(o, &live)) return false;
	SampleTrack(s, packed, p.samples, root);
	int kn = Clamp((int)(now/COOP_CUT_RATE + 0.5f), 0, p.samples - 1);
	CVector off = live.pos - o->GetMatrix()*root[kn];
	float hip = live.topZ - live.feetZ > COOP_CUT_SEATED ? live.pos.z - (live.feetZ - COOP_CUT_TOE) : COOP_CUT_HIP;
	int j = p.tracks++;
	for(int i = 0; i < p.samples; i++){
		root[i] = o->GetMatrix()*root[i] + off;
		zs[i] = root[i].z;
	}
	qsort(zs, p.samples, sizeof(float), CompareFloat);
	float usual = zs[p.samples/2], floor;
	for(int i = 0; i < p.samples; i++){
		bool hard = FloorAt(root[i].x, root[i].y, root[i].z, root[i].z - hip, hip, floor);
		p.seated[j][i] = hard ? root[i].z - floor < hip - COOP_CUT_SIT_DROP : root[i].z < usual - COOP_CUT_SIT_DROP;
		p.at[j][i] = CVector(root[i].x, root[i].y, p.seated[j][i] ? (hard ? floor : usual - hip) : root[i].z - hip);
	}
	return true;
}
// where the actors stand at some time is floor, whatever the collision has: kept half a metre apart
static void
PlanKnown(CutFollow &f)
{
	const CutPlan &p = f.plan;
	f.knownN = 0;
	for(int j = 0; j < p.tracks; j++)
		for(int i = 0; i < p.samples && f.knownN < COOP_CUT_KNOWN; i++){
			if(p.seated[j][i]) continue;
			bool seen = false;
			for(int k = 0; k < f.knownN && !seen; k++)
				seen = Flat(f.known[k], p.at[j][i]) < COOP_CUT_CRUMB && Abs(f.known[k].z - p.at[j][i].z) < COOP_CUT_STEP;
			if(!seen) f.known[f.knownN++] = p.at[j][i];
		}
}

// a camera spline (TheCamera's path: a key count, then per key its time, its point and its handles in and out) at time t. Keys closer in
// time than a cut are a jump: no curve between them
static CVector
PathAt(const float *d, int keys, float t)
{
	const float *a = d + 1, *b;
	for(int k = 0; k + 1 < keys; k++){
		a = d + 1 + 10*k;
		b = a + 10;
		if(t >= b[0] || b[0] - a[0] <= COOP_CUT_CUT_DT) continue;
		float u = t <= a[0] ? 0.0f : (t - a[0])/(b[0] - a[0]), v = 1.0f - u;
		CVector p0(a[1], a[2], a[3]), p1(a[7], a[8], a[9]), p2(b[4], b[5], b[6]), p3(b[1], b[2], b[3]);
		return (p0*(v*v*v) + p1*(3.0f*v*v*u) + p2*(3.0f*v*u*u) + p3*(u*u*u)) + CCutsceneMgr::ms_cutsceneOffset;
	}
	const float *last = d + 1 + 10*(keys - 1);
	return CVector(last[1], last[2], last[3]) + CCutsceneMgr::ms_cutsceneOffset;
}
// the lens spline (a key count, then per key its time, its width and its handles in and out) at time t, as PathAt
static float
LensAt(const float *d, int keys, float t)
{
	for(int k = 0; k + 1 < keys; k++){
		const float *a = d + 1 + 4*k, *b = a + 4;
		if(t >= b[0] || b[0] - a[0] <= COOP_CUT_CUT_DT) continue;
		float u = t <= a[0] ? 0.0f : (t - a[0])/(b[0] - a[0]), v = 1.0f - u;
		return a[1]*(v*v*v) + a[3]*(3.0f*v*v*u) + b[2]*(3.0f*v*u*u) + b[1]*(u*u*u);
	}
	return d[1 + 4*(keys - 1) + 1];
}
static int
PathKeys(const float *d)
{
	return d && d[0] >= 2.0f && d[0] < 80.0f ? (int)d[0] : 0;
}
// the camera at every sample and the shots between its jumps; no path: one shot
static void
PlanCamera(CutPlan &p, float length)
{
	const float *src = COOP_CAM_PATH(2), *dst = COOP_CAM_PATH(3), *lens = COOP_CAM_PATH(0);
	int ks = PathKeys(src), kd = PathKeys(dst), kf = PathKeys(lens);
	float cuts[COOP_CUT_SHOTS];
	int n = 0;
	p.haveCam = ks && kd;
	for(const float *d : { src, dst }){
		int keys = d == src ? ks : kd;
		for(int k = 0; k + 1 < keys && p.haveCam; k++){
			const float *a = d + 1 + 10*k, *b = a + 10;
			if(b[0] - a[0] > COOP_CUT_CUT_DT || b[0] <= COOP_CUT_CUT_MERGE || b[0] >= length) continue;
			bool seen = false;
			for(int i = 0; i < n && !seen; i++) seen = Abs(cuts[i] - b[0]) < COOP_CUT_CUT_MERGE;
			if(!seen && n < COOP_CUT_SHOTS - 1) cuts[n++] = b[0];
		}
	}
	qsort(cuts, n, sizeof(float), CompareFloat);
	p.shots = n + 1;
	for(int i = 0; i < p.shots; i++){
		p.shot[i].t0 = i ? cuts[i - 1] : 0.0f;
		p.shot[i].t1 = i < n ? cuts[i] : length;
	}
	for(int k = 0; k < p.samples && p.haveCam; k++){
		p.cam[k] = PathAt(src, ks, k*COOP_CUT_RATE) - CVector(0.0f, 0.0f, COOP_CAM_DROP());
		p.look[k] = PathAt(dst, kd, k*COOP_CUT_RATE) - CVector(0.0f, 0.0f, COOP_CAM_DROP());
		p.fov[k] = kf ? LensAt(lens, kf, k*COOP_CUT_RATE) : 70.0f;
	}
}

// m is in the way of the line from the camera to an actor, before it (it would hide the actor; behind it, it is only hidden itself)
static bool
Blocks(const CVector &cam, const CVector &actor, const CVector &m)
{
	CVector2D to(actor.x - cam.x, actor.y - cam.y), at(m.x - cam.x, m.y - cam.y);
	float len = to.Magnitude();
	if(len < 0.01f) return false;
	float along = (at.x*to.x + at.y*to.y)/len;
	// two bodies overlap on screen when their angles differ by less than their half widths over their distances
	return along > 0.0f && along < len && Abs(at.x*to.y - at.y*to.x)/len < 0.5f*COOP_CUT_SIGHT*(1.0f + along/len);
}
// a mark keeps out of every actor's way, every camera line and the lens for the whole shot (from sample k0 to k1); first: the actor
// tracks checked from this one (the lead is skipped walking beside it)
static bool
MarkFree(const CutPlan &p, int k0, int k1, const CVector &m, int first, bool camLines)
{
	for(int k = k0; k <= k1; k++){
		for(int j = first; j < p.tracks; j++)
			if(Flat(m, p.at[j][k]) < COOP_CUT_ROOM) return false;
		if(!p.haveCam || !camLines) continue;
		if(Flat(m, p.cam[k]) < COOP_CUT_LENS) return false;
		for(int j = 0; j < p.tracks; j++)	// the lead and those in its talk: a guest across the deck may be covered
			if(Flat(p.at[j][k], p.at[0][k]) < COOP_CUT_TALK && Blocks(p.cam[k], p.at[j][k], m)) return false;
	}
	return true;
}
// where a point is in the frame at sample k: across and up from its middle to its edges (-1..1); false behind the lens
bool
CutsceneInFrame(const CutPlan &p, int k, const CVector &at, float &x, float &y)
{
	CVector ahead = p.look[k] - p.cam[k], to = at - p.cam[k];
	if(ahead.Magnitude() < 0.01f) return false;
	ahead.Normalise();
	CVector right = CrossProduct(ahead, CVector(0.0f, 0.0f, 1.0f));
	if(right.Magnitude() < 0.01f) return false;
	right.Normalise();
	CVector up = CrossProduct(right, ahead);
	float depth = DotProduct(to, ahead), half = tanf(DEGTORAD(Clamp(p.fov[k], 10.0f, 120.0f))*0.5f);
	if(depth < 0.3f) return false;
	x = DotProduct(to, right)/(depth*half);
	y = DotProduct(to, up)/(depth*half*COOP_CUT_ASPECT);
	return true;
}
// how well a mark does (less is better): first seen in the frame (its chest, not behind an actor) for most of the shot, then near the
// liked distance from the lead, at a side of the frame, no nearer the lens than the lead (bigger than it) nor far behind it (tiny), off the
// line between the lead and those it talks to; where it stood the shot before and on the same side only break ties
static float
MarkScore(const CutPlan &p, int k0, int k1, const CVector &middle, const CVector &m, const CVector *before)
{
	int km = (k0 + k1)/2;
	float d = Flat(m, middle), score = 0.5f*Abs(d - COOP_CUT_LIKE) + 2.0f*Max(0.0f, COOP_CUT_NEAR - d) + 0.5f*Max(0.0f, d - COOP_CUT_FAR);
	if(before && Flat(*before, m) < 0.05f) score -= 0.3f;
	for(int a = 1; a < p.tracks; a++){
		CVector2D ab(p.at[a][km].x - p.at[0][km].x, p.at[a][km].y - p.at[0][km].y), am(m.x - p.at[0][km].x, m.y - p.at[0][km].y);
		float len = ab.Magnitude(), along = len > 0.01f ? (am.x*ab.x + am.y*ab.y)/len : 0.0f;
		if(len < COOP_CUT_TALK && along > 0.0f && along < len && Abs(am.x*ab.y - am.y*ab.x)/len < 0.6f) score += 2.0f;
	}
	if(!p.haveCam) return score;
	int seen = 0, looks = 0;
	float middleX = 0.0f;
	for(int k = k0; k <= k1; k += 3){
		float x, y;
		CVector chest = m + CVector(0.0f, 0.0f, COOP_CUT_CHEST);
		looks++;
		if(!CutsceneInFrame(p, k, chest, x, y) || Abs(x) > COOP_CUT_EDGE || Abs(y) > COOP_CUT_EDGE) continue;
		bool hid = false;
		float tl = Flat(m, p.cam[k]);
		for(int a = 0; a < p.tracks && !hid; a++) hid = Flat(p.at[a][k], p.cam[k]) < tl - 0.3f && Blocks(p.cam[k], m, p.at[a][k]);
		if(hid) continue;
		seen++;
		middleX += Abs(x);
	}
	score += COOP_CUT_SEEN*(1.0f - (float)seen/Max(1, looks));
	if(seen && middleX/seen < COOP_CUT_THIRD) score += 0.5f;
	float tl = Flat(m, p.cam[km]), ll = Flat(middle, p.cam[km]);
	if(tl < ll - 0.5f) score += 1.0f;
	if(tl > 2.5f*ll && tl > ll + 4.0f) score += 1.5f;
	if(before){
		CVector2D lv(middle.x - p.cam[km].x, middle.y - p.cam[km].y);
		float now = lv.x*(m.y - middle.y) - lv.y*(m.x - middle.x), then = lv.x*(before->y - middle.y) - lv.y*(before->x - middle.x);
		if(now*then < 0.0f) score += 0.3f;
	}
	return score;
}
// the actors' middle at sample k, the nearer to `from` the more they count; the lead alone when it is the only one
static CVector
ActorsMiddle(const CutPlan &p, int k, const CVector &from)
{
	CVector sum(0.0f, 0.0f, 0.0f);
	float w = 0.0f;
	for(int j = 0; j < p.tracks; j++){
		float c = 1.0f/(1.0f + Flat(p.at[j][k], from));
		sum += p.at[j][k]*c;
		w += c;
	}
	return sum*(1.0f/w);
}
static int cutNoGround, cutNoRoom, cutNoProp, cutNoWall;	// the last PlanStand's marks turned down, by why (the plan's log)
// the best mark for a shot: rings round the lead's middle in it, then where the actors stood; false none passes
static bool
PlanStand(CutFollow &f, CutShot &s, int k0, int k1, const CVector &middle, CObject **props, int nprops, const CVector *before)
{
	const CutPlan &p = f.plan;
	int km = (k0 + k1)/2;
	CVector away(1.0f, 0.0f, 0.0f);
	if(p.haveCam && Flat(middle, p.cam[km]) > 0.01f){
		away = CVector(middle.x - p.cam[km].x, middle.y - p.cam[km].y, 0.0f);
		away.Normalise();
		away = CVector(-away.y, away.x, 0.0f);
	}
	static const float rings[] = { 1.8f, 1.4f, 2.2f, 2.5f, 1.2f, 1.0f, 3.0f, 3.6f, 4.5f, 6.0f };
	CVector tries[1 + ARRAY_SIZE(rings)*COOP_CUT_RINGS + COOP_CUT_KNOWN];
	int n = 0;
	if(before) tries[n++] = *before;
	for(float r : rings)
		for(int i = 0; i < COOP_CUT_RINGS; i++){
			float turn = ((i + 1)/2)*(2.0f*PI/COOP_CUT_RINGS)*(i & 1 ? 1.0f : -1.0f);
			tries[n++] = middle + CVector(away.x*Cos(turn) - away.y*Sin(turn), away.x*Sin(turn) + away.y*Cos(turn), 0.0f)*r;
		}
	for(int k = 0; k < f.knownN; k++){
		float d = Flat(f.known[k], middle);
		if(d >= COOP_CUT_ROOM && d <= COOP_CUT_KNOWN_MOST) tries[n++] = f.known[k];
	}
	float best = 1e9f;
	cutNoGround = cutNoRoom = cutNoProp = cutNoWall = 0;
	for(int i = 0; i < n; i++){
		CVector m(tries[i].x, tries[i].y, middle.z);
		bool solid;
		float d = Flat(m, middle);
		if(d < COOP_CUT_ROOM || d > COOP_CUT_KNOWN_MOST) continue;
		if(!Ground(f, m, &solid)){
			cutNoGround++;
			continue;
		}
		if(!MarkFree(p, k0, k1, m, 0, true)){
			cutNoRoom++;
			continue;
		}
		bool prop = false;
		for(int q = 0; q < nprops && !prop; q++) prop = PropGap(props[q], m) < COOP_CUT_BODY;
		if(prop){
			cutNoProp++;
			continue;
		}
		if(!WayClear(middle, m)
			|| (solid && CWorld::TestSphereAgainstWorld(m + CVector(0.0f, 0.0f, 0.9f), 0.3f, nil, true, true, false, true, true, false))){
			cutNoWall++;
			continue;
		}
		float score = MarkScore(p, k0, k1, middle, m, before);
		if(score >= best) continue;
		best = score;
		s.mark = m;
	}
	if(best > 1e8f) return false;
	s.heading = HeadingTo(s.mark, ActorsMiddle(p, km, s.mark));
	return true;
}

// the lead's way at sample k (flat, unit): over a second round it, else the shot's whole way, else none
static CVector
LeadWay(const CutPlan &p, int k, int k0, int k1)
{
	CVector d = p.at[0][Min(k + COOP_CUT_TANGENT, k1)] - p.at[0][Max(k - COOP_CUT_TANGENT, k0)];
	d.z = 0.0f;
	if(d.Magnitude() < 0.3f) d = p.at[0][k1] - p.at[0][k0];
	d.z = 0.0f;
	if(d.Magnitude() < 0.01f) return CVector(0.0f, 0.0f, 0.0f);
	d.Normalise();
	return d;
}
// walking beside the lead at sample k: to its side and a little behind; side 0 follows right behind it (one walking with it at both its sides)
static CVector
WalkPoint(const CutPlan &p, int k, int k0, int k1, float side)
{
	CVector way = LeadWay(p, k, k0, k1), left(-way.y, way.x, 0.0f);
	return p.at[0][k] + left*(side*COOP_CUT_SIDE) - way*((side ? 0.5f : 1.3f)*COOP_CUT_SIDE);
}
// how far the walk beside the lead keeps to ground, out of the other actors' way and out of the shot's lens and lines: its last good
// sample, k0 - 1 for none
static int
WalkOk(CutFollow &f, int k0, int k1, float side)
{
	for(int k = k0; k <= k1; k++){
		CVector w = WalkPoint(f.plan, k, k0, k1, side);
		if(!Ground(f, w, nil) || !MarkFree(f.plan, k, k, w, 1, true)) return k - 1;
	}
	return k1;
}

// a shot's one thing to do: out of it (the lead sits most of it, a close-up), walk beside the lead (it goes a way), or stand on a mark
static void
PlanShot(CutFollow &f, int i, CObject **props, int nprops)
{
	CutPlan &p = f.plan;
	CutShot &s = p.shot[i];
	int k0 = Clamp((int)(s.t0/COOP_CUT_RATE + 0.5f), 0, p.samples - 1), k1 = Clamp((int)(s.t1/COOP_CUT_RATE), k0, p.samples - 1);
	int seated = 0;
	float close = 0.0f, travel = 0.0f;
	CVector middle(0.0f, 0.0f, 0.0f);
	for(int k = k0; k <= k1; k++){
		seated += p.seated[0][k];
		middle += p.at[0][k];
		travel = Max(travel, Flat(p.at[0][k], p.at[0][k0]));
		if(p.haveCam) close += 2.0f*(p.look[k] - p.cam[k]).Magnitude()*tanf(DEGTORAD(p.fov[k])*0.5f);
	}
	middle = middle*(1.0f/(k1 - k0 + 1));
	const CVector *before = i && p.shot[i - 1].mode == 's' ? &p.shot[i - 1].mark : nil;
	s.mode = 'a';
	s.why = nil;
	s.walkEnd = k1;
	cutNoGround = cutNoRoom = cutNoProp = cutNoWall = 0;
	if(2*seated > k1 - k0 + 1 && travel > COOP_CUT_TRAVEL) s.why = "the lead rides";	// sat at a desk or on a seat it is stood beside
	else if(p.haveCam && close/(k1 - k0 + 1) < COOP_CUT_CLOSE) s.why = "a close-up";
	else if(travel > COOP_CUT_TRAVEL){
		float far = p.haveCam ? 1.0f : 0.0f;	// the side away from the camera first: the lead stays in front
		if(p.haveCam){
			CVector l = WalkPoint(p, k0, k0, k1, 1.0f), r = WalkPoint(p, k0, k0, k1, -1.0f);
			far = (l - p.cam[k0]).Magnitude() >= (r - p.cam[k0]).Magnitude() ? 1.0f : -1.0f;
		}
		int most = k0 + (int)(COOP_CUT_WALK_MOST*(k1 - k0));	// stopping for the shot's end tail is fine (the lead has stopped too)
		for(float side : { far ? far : 1.0f, far ? -far : -1.0f, 0.0f }){
			int end = WalkOk(f, k0, k1, side);
			if(end < most) continue;
			if(s.mode == 'w' && end <= s.walkEnd) continue;
			s.mode = 'w';
			s.side = side;
			s.walkEnd = end;
		}
	}
	if(s.mode == 'a' && !s.why){
		if(PlanStand(f, s, k0, k1, middle, props, nprops, before)) s.mode = 's';
		else s.why = travel > COOP_CUT_TRAVEL ? "no way beside the lead, no mark out of the shot's way" : "no mark out of the shot's way";
	}
	for(const CoopCutOverride *o = gameCutOverrides; o->scene; o++){
		if(strcmp(o->scene, CCutsceneMgr::ms_cutsceneName) || o->shot != i) continue;
		s.mode = o->mode;
		s.mark = CVector(o->x, o->y, o->z);
		s.heading = o->heading;
		s.why = "planned by hand";
	}
	if(s.mode == 's')
		printf("[COOP] cutscene follower plan %.8s shot %d %.1f-%.1f: stand %.1f %.1f %.1f %.0f\n", CCutsceneMgr::ms_cutsceneName, i, s.t0,
			s.t1, s.mark.x, s.mark.y, s.mark.z, RADTODEG(s.heading));
	else if(s.mode == 'w')
		printf("[COOP] cutscene follower plan %.8s shot %d %.1f-%.1f: walk side %s to %.1f\n", CCutsceneMgr::ms_cutsceneName, i, s.t0,
			s.t1, s.side > 0.0f ? "L" : s.side < 0.0f ? "R" : "behind", s.walkEnd*COOP_CUT_RATE);
	else printf("[COOP] cutscene follower plan %.8s shot %d %.1f-%.1f: absent (%s; marks off the ground %d, in the way %d, in a prop %d,"
		" behind a wall %d)\n", CCutsceneMgr::ms_cutsceneName, i, s.t0, s.t1, s.why, cutNoGround, cutNoRoom, cutNoProp, cutNoWall);
}

// the scene read whole: its actors' paths, its camera and shots, then each shot's plan. No track for the lead: nothing planned
static void
Plan(CutFollow &f)
{
	CutPlan &p = f.plan;
	CObject *props[COOP_CUT_ACTORS];
	int nprops = 0;
	bool packed;
	float now, length = 0.0f;
	f.planned = true;
	p.samples = p.tracks = p.shots = 0;
	if(!RootTrack((RpClump*)f.lead->m_rwObject, packed, now, length)) return;
	int ks = PathKeys(COOP_CAM_PATH(2));
	if(ks) length = Max(length, COOP_CAM_PATH(2)[1 + 10*(ks - 1)]);
	p.samples = Clamp((int)(length/COOP_CUT_RATE) + 1, 1, COOP_CUT_SAMPLES);
	length = (p.samples - 1)*COOP_CUT_RATE;
	if(!PlanTrack(p, f.lead)){
		p.samples = 0;
		return;
	}
	CoopBodyPose lp;
	GameBodyPose(f.lead, &lp);
	for(int i = 0; i < (int)CCutsceneMgr::ms_numCutsceneObjs; i++){
		CObject *o = CCutsceneMgr::ms_pCutsceneObjects[i];
		if(!o || o == f.lead || o == f.follow || !o->m_rwObject || !o->m_entryInfoList.first) continue;
		if(IsPedObject(o)) PlanTrack(p, o);
		else if(nprops < COOP_CUT_ACTORS && o->bIsVisible && o->GetColModel() && o->GetBoundRadius() <= COOP_CUT_PROP
			&& PropGap(o, CVector(lp.pos.x, lp.pos.y, lp.feetZ)) > 0.0f) props[nprops++] = o;
	}
	PlanKnown(f);
	PlanCamera(p, length);
	printf("[COOP] cutscene follower plan %.8s: %.1f s, %d actors, %d shots%s, %d floor points\n", CCutsceneMgr::ms_cutsceneName, length,
		p.tracks, p.shots, p.haveCam ? "" : " (no camera path: one shot)", f.knownN);
	for(int i = 0; i < p.shots; i++) PlanShot(f, i, props, nprops);
}

static int
ShotAt(const CutPlan &p, float t)
{
	int i = 0;
	while(i + 1 < p.shots && t >= p.shot[i].t1) i++;
	return i;
}
// standing: put on its mark at the cut, then turned to the actors' middle when that has gone well round
static void
StandFrame(CutFollow &f, const CutShot &s, int k, bool cut, float dt)
{
	if(cut || f.hidden){
		f.pos = CVector(s.mark.x, s.mark.y, s.mark.z + f.footOffset);
		f.heading = f.faceHeading = s.heading;
		SetGait(f, 0, 0.0f);
		return;
	}
	float want = HeadingTo(s.mark, ActorsMiddle(f.plan, k, s.mark));
	if(Abs(CGeneral::LimitRadianAngle(want - f.faceHeading)) > COOP_CUT_AIM) f.faceHeading = want;
	Turn(f, f.faceHeading, COOP_CUT_TURN_STAND, dt);
}
// walking: where the plan has it beside the lead at this moment, turned along its way, the walk or the run played at its pace
static void
WalkFrame(CutFollow &f, const CutShot &s, float t, bool cut, float dt)
{
	const CutPlan &p = f.plan;
	int k0 = Clamp((int)(s.t0/COOP_CUT_RATE + 0.5f), 0, p.samples - 1), k1 = Clamp((int)(s.t1/COOP_CUT_RATE), k0, p.samples - 1);
	float u = t/COOP_CUT_RATE;
	int k = Clamp((int)u, k0, s.walkEnd), kn = Min(k + 1, s.walkEnd);
	u = Clamp(u - k, 0.0f, 1.0f);
	CVector w = WalkPoint(p, k, k0, k1, s.side)*(1.0f - u) + WalkPoint(p, kn, k0, k1, s.side)*u;
	if(!Ground(f, w, nil)) w.z = p.at[0][k].z;
	CVector way = WalkPoint(p, Min(k + 3, s.walkEnd), k0, k1, s.side) - WalkPoint(p, k, k0, k1, s.side);
	float speed = cut || f.hidden ? 0.0f : Flat(w, f.pos)/dt;
	if(cut || f.hidden) f.heading = HeadingTo(p.at[0][k], p.at[0][kn]);
	if(Flat(way, CVector(0.0f, 0.0f, 0.0f)) > 0.05f) Turn(f, Atan2(-way.x, way.y), COOP_CUT_TURN_WALK, dt);
	f.pos = CVector(w.x, w.y, w.z + f.footOffset);
	SetGait(f, speed < 0.3f ? 0 : speed > 3.0f ? 2 : 1, speed);
}

// standing, the head looks about as a person's does: at the actors' middle mostly, now and then off to one side, each look held 2-5 s
// and reached at about 90 deg/s, eased; within 50 deg of the body. The same looks at the same times on both games (no randomness)
static void
Head(CutFollow &f, const CutShot &s, int k, float dt)
{
	static const float aside[6] = { 0.0f, 0.0f, 35.0f, 0.0f, -40.0f, 20.0f };
	static const float holds[7] = { 3.2f, 2.4f, 4.6f, 2.0f, 3.8f, 5.0f, 2.7f };
	float want = 0.0f;
	if(s.mode == 's' && !f.gait){
		if(f.clock >= f.headTill){
			f.heads++;
			f.headTill = f.clock + holds[f.heads % 7];
			f.headWant = aside[f.heads % 6];
		}
		CVector body = CVector(f.pos.x, f.pos.y, f.pos.z - f.footOffset);
		float middle = RADTODEG(CGeneral::LimitRadianAngle(HeadingTo(body, ActorsMiddle(f.plan, k, body)) - f.heading));
		want = Clamp(f.headWant ? f.headWant : middle, -COOP_CUT_HEAD, COOP_CUT_HEAD);
	}else
		f.headTill = 0.0f;
	float d = want - f.headDeg;
	f.headDeg += Clamp(d*Min(1.0f, 4.0f*dt), -COOP_CUT_HEAD_RATE*dt, COOP_CUT_HEAD_RATE*dt);
	if(Abs(f.headDeg) < 0.5f && !want) return;
	if(GameTurnHead(f.follow, f.headDeg) || f.headSaid) return;
	f.headSaid = true;
	printf("[COOP] cutscene follower head turns not done in this game\n");
}

// both, after the world step: the follower made, planned, then each frame doing what its shot's plan says
void
CutsceneFollowerFrame(void)
{
	CutFollow &f = coopLink.cutFollow;
	if(!f.lead) return;
	if(!InScene(f.lead, f.leadRef)){	// the scene's data went (done, skipped, cleared): the engine freed both
		if(f.saidMade) printf("[COOP] cutscene follower gone with its scene\n");
		memset(&f, 0, sizeof(f));
		return;
	}
	if(f.follow && !InScene(f.follow, f.followRef)) f.follow = nil;
	if(coopState != COOP_LINKED || !haveRemote){
		Hide(f, "the link is down");
		return;
	}
	if(!CCutsceneMgr::IsRunning() || !f.lead->m_entryInfoList.first) return;
	if(!f.follow && !MakeFollower(f)) return;
	float dt = CTimer::GetTimeStep()/50.0f;
	if(dt <= 0.0f) return;
	f.clock += dt;
	if(++f.frames < 3) return;	// the idle's first frames played: its bones measured
	if(!f.calibrated) Calibrate(f);
	CoopBodyPose lp;
	if(!GameBodyPose(f.lead, &lp)){
		Hide(f, "the lead has no bones");
		return;
	}
	f.leadSeen = lp.pos;
	f.haveLeadSeen = true;
	if(!f.planned){
		Plan(f);
		f.shotNow = -1;
	}
	if(f.leadAttached){
		Hide(f, "the lead rides a vehicle");
		return;
	}
	if(!f.plan.samples){
		Hide(f, "the scene's anims could not be read");
		return;
	}
	float t = CCutsceneMgr::GetCutsceneTimeInMilleseconds()/1000.0f;
	int i = ShotAt(f.plan, t);
	const CutShot &s = f.plan.shot[i];
	bool cut = i != f.shotNow;
	f.shotNow = i;
	if(s.mode == 'a'){
		Hide(f, s.why);
		return;
	}
	if(s.mode == 's') StandFrame(f, s, Clamp((int)(t/COOP_CUT_RATE), 0, f.plan.samples - 1), cut, dt);
	else WalkFrame(f, s, t, cut, dt);
	Idles(f);
	Apply(f);
	Head(f, s, Clamp((int)(t/COOP_CUT_RATE), 0, f.plan.samples - 1), dt);
}
