// The other player in a story cutscene. The scene's own player object (the lead, CCoop::CutsceneLead) is one player; the follower is the
// other, a cutscene object this game makes for itself once the scene runs. Nothing else sees it: no script handle, no list, no packet
// (a cutscene object is never synced), and the engine frees it with the scene's data. The scene is planned whole at its start, as a
// director would: every actor's path is read from its anim and the camera's from its splines, the shots are where the camera jumps, and
// each shot gets one thing to do: stand on one mark, walk beside the lead, or stay out of it. The marks are chosen for all the shots at
// once: a person stays where they are while the camera goes round. Where the scene leaves it, it walks to its next mark in view; put there
// by a cut costs more than being out of a shot or two. Both games read the same data and plan alike; only the head and the turns to
// whoever speaks are each game's own.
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
#define COOP_CUT_ROOM_MOVING 1.0f	// from one that walks
#define COOP_CUT_ROOM_PASS 0.6f	// walking to its mark it passes them this near
#define COOP_CUT_REACH 1.0f	// a mark this near where an actor stood shares its floor
#define COOP_CUT_LENS 1.2f	// from the camera at least (nearer, the size term keeps it off unless nothing else is seen)
#define COOP_CUT_SIGHT 0.7f	// off every line from the camera to an actor
#define COOP_CUT_COVER 0.25f	// a body's half width: it covers what stands behind it this near the line
#define COOP_CUT_TALK 4.0f	// actors this near the lead are in its talk: kept in view, not stood between
#define COOP_CUT_NEAR 1.2f	// from the lead's middle in the shot: liked between these, best at the third; a small room may need it
#define COOP_CUT_FAR 2.5f	// nearer or further (to the most), at a cost
#define COOP_CUT_LIKE 1.8f
#define COOP_CUT_MOST 6.0f	// a ring's mark at most this far; where an actor stood, the further one
#define COOP_CUT_KNOWN_MOST 8.0f
#define COOP_CUT_SEEN_MOST 12.0f	// one kept from another shot, seen this much of this one
#define COOP_CUT_SEEN_SOME 0.25f
#define COOP_CUT_WALK_MOST 0.8f	// a walk beside the lead kept up this much of its shot will do
#define COOP_CUT_TRAVEL 3.0f	// the lead moves this far in a shot: walked with
#define COOP_CUT_CLOSE 1.5f	// the frame this narrow (m) where the camera looks: a close-up, nobody else in it
#define COOP_CUT_SIDE 1.0f	// walking: this far to the lead's side and half that behind
#define COOP_CUT_TANGENT 5	// samples either side: the lead's way at a moment
#define COOP_CUT_HEAD 50.0f	// deg: the head turned at most this far off the body, at most this fast
#define COOP_CUT_HEAD_RATE 90.0f
#define COOP_CUT_AIM 1.1f	// rad: what it attends to is this far round it, for COOP_CUT_AIM_WAIT s, before it turns; COOP_CUT_AIM_REST s apart
#define COOP_CUT_AIM_WAIT 1.5f
#define COOP_CUT_AIM_REST 4.0f
#define COOP_CUT_JAW 0.15f	// rad/s, smoothed: a jaw moving faster speaks
#define COOP_CUT_JAW_OVER 1.4f	// another speaker takes over when its jaw moves this many times faster
#define COOP_CUT_JAW_HOLD 2.5f	// s it still attends to a speaker who has stopped
#define COOP_CUT_EDGE 0.85f	// a chest inside this much of the frame (from its middle to its edge): seen whole enough
#define COOP_CUT_THIRD 0.2f	// off the frame's middle at least: a side of the frame, the lead keeps the middle
#define COOP_CUT_CHEST 1.1f	// a standing body's chest over its feet
// the plan's costs; a shot's own count by its length (a glance matters less than a long take)
#define COOP_CUT_SEEN 8.0f	// a shot spent out of the frame
#define COOP_CUT_HIDDEN 10.0f	// a shot it must be hidden in: it would be in the way where it stands
#define COOP_CUT_GONE 11.0f	// the same: the scene has gone too far from its mark, or behind a wall
#define COOP_CUT_HIDDEN_CLOSE 1.0f	// hidden in a close-up: nobody misses it
#define COOP_CUT_MOVE_JUMP 28.0f	// another mark it cannot walk to: a jump, whatever was seen between
#define COOP_CUT_MOVE_SCENE 5.0f	// another mark when the scene itself has gone on (the lead's middle over COOP_CUT_MOST away): it goes with it
#define COOP_CUT_AWAY 4.0f	// s hidden in the shot before: it comes back where the scene is at the same cost
#define COOP_CUT_MOVE_WALK 6.0f	// another mark it walks to at the shot's start
#define COOP_CUT_MOVE_ALONG 2.0f	// the same when the lead has gone on over a metre too
#define COOP_CUT_MOVE_METRE 0.5f	// and for each metre
#define COOP_CUT_POP 2.0f	// hidden in one shot and shown in the next
#define COOP_CUT_STROLL 0.5f	// a walk beside the lead
#define COOP_CUT_WEIGH 4.0f	// s: a shot this long counts once
#define COOP_CUT_SPOTS 256	// marks weighed for the whole scene, COOP_CUT_SHOT_SPOTS from each shot, COOP_CUT_APART m apart
#define COOP_CUT_SHOT_SPOTS 10
#define COOP_CUT_APART 0.7f
#define COOP_CUT_ASPECT 0.75f	// the frame's height over its width
#define COOP_CUT_RINGS 16	// marks round the lead on each ring

CutPlan cutPlan;
static CObject *cutProps[COOP_CUT_ACTORS];	// the scene's props, while it is planned
static int cutPropsN;
static CVector cutRoot[COOP_CUT_SAMPLES];	// the track being read
static float cutHeights[COOP_CUT_SAMPLES];	// its heights in order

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
// a track's root at n samples from time t0 (in its clump), its last key held after its end
static void
SampleTrack(const CAnimBlendSequence *s, bool packed, float t0, int n, CVector *out)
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
		float t = t0 + i*COOP_CUT_RATE;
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
	CVector *root = cutRoot;
	float *zs = cutHeights;
	bool packed;
	float now, length;
	CoopBodyPose live;
	const CAnimBlendSequence *s = RootTrack((RpClump*)o->m_rwObject, packed, now, length);
	if(!s || p.tracks >= COOP_CUT_TRACKS || !GameBodyPose(o, &live)) return false;
	SampleTrack(s, packed, 0.0f, p.samples, root);
	CVector rootNow;	// at the very time of its bones: a track can jump within its first sample
	SampleTrack(s, packed, now, 1, &rootNow);
	CVector off = live.pos - o->GetMatrix()*rootNow;
	float hip = live.topZ - live.feetZ > COOP_CUT_SEATED ? live.pos.z - (live.feetZ - COOP_CUT_TOE) : COOP_CUT_HIP;
	int j = p.tracks++;
	p.actor[j] = o;
	p.actorRef[j] = CPools::GetObjectRef(o);
	for(int i = 0; i < p.samples; i++){
		root[i] = o->GetMatrix()*root[i] + off;
		zs[i] = root[i].z;
	}
	qsort(zs, p.samples, sizeof(float), CompareFloat);
	float usual = zs[p.samples/2], floor = 0.0f;
	bool hard = false;
	int probed = -1;
	for(int i = 0; i < p.samples; i++){
		if(probed < 0 || (root[i] - root[probed]).Magnitude() > 0.05f){	// one standing still has the same floor
			hard = FloorAt(root[i].x, root[i].y, root[i].z, root[i].z - hip, hip, floor);
			probed = i;
		}
		p.seated[j][i] = hard ? root[i].z - floor < hip - COOP_CUT_SIT_DROP : root[i].z < usual - COOP_CUT_SIT_DROP;
		p.at[j][i] = CVector(root[i].x, root[i].y, p.seated[j][i] ? (hard ? floor : usual - hip) : root[i].z - hip);
	}
	return true;
}
// where the actors stand at some time is floor, whatever the collision has: kept half a metre apart
static void
PlanKnown(CutFollow &f)
{
	const CutPlan &p = cutPlan;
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
// an actor's body covers the middle of one on m, seen from the camera; one looking out past its shoulder is seen
static bool
Covers(const CVector &cam, const CVector &m, const CVector &actor)
{
	CVector2D to(m.x - cam.x, m.y - cam.y), at(actor.x - cam.x, actor.y - cam.y);
	float len = to.Magnitude();
	if(len < 0.01f) return false;
	return at.x*to.x + at.y*to.y > 0.0f && Abs(at.x*to.y - at.y*to.x)/len < COOP_CUT_COVER;
}
// an actor walks at sample k: over 0.4 m/s across half a second
static bool
Moving(const CutPlan &p, int j, int k)
{
	return Flat(p.at[j][Min(k + 3, p.samples - 1)], p.at[j][Max(k - 2, 0)]) > 0.2f;
}
// a mark keeps out of every actor's way, every camera line and the lens for the whole shot (from sample k0 to k1); first: the actor
// tracks checked from this one (the lead is skipped walking beside it)
static bool
MarkFree(const CutPlan &p, int k0, int k1, const CVector &m, int first, bool camLines)
{
	for(int k = k0; k <= k1; k++){
		for(int j = first; j < p.tracks; j++)
			if(Flat(m, p.at[j][k]) < (Moving(p, j, k) ? COOP_CUT_ROOM_MOVING : COOP_CUT_ROOM)) return false;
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
// how much of a shot a body on m is seen in (0 to 1): its chest in the frame, not behind an actor; side: how far off the frame's middle
static float
SeenShare(const CutPlan &p, const CutShot &s, const CVector &m, float &side)
{
	int seen = 0, looks = 0;
	side = 0.0f;
	for(int k = s.k0; k <= s.k1; k += 3){
		float x, y;
		looks++;
		if(!CutsceneInFrame(p, k, m + CVector(0.0f, 0.0f, COOP_CUT_CHEST), x, y) || Abs(x) > COOP_CUT_EDGE || Abs(y) > COOP_CUT_EDGE) continue;
		bool hid = false;
		float tl = Flat(m, p.cam[k]);
		for(int a = 0; a < p.tracks && !hid; a++) hid = Flat(p.at[a][k], p.cam[k]) < tl - 0.3f && Covers(p.cam[k], m, p.at[a][k]);
		if(hid) continue;
		seen++;
		side += Abs(x);
	}
	if(seen) side /= seen;
	return (float)seen/Max(1, looks);
}
// how well a mark does in a shot (less is better): seen in it, near the liked distance from the lead, at a side of the frame, no nearer
// the lens than the lead (bigger than it) nor far behind it (tiny), off the line between the lead and those it talks to
static float
MarkScore(const CutPlan &p, const CutShot &s, const CVector &m, float &seen)
{
	int km = (s.k0 + s.k1)/2;
	float d = Flat(m, s.middle), score = 0.25f*Abs(d - COOP_CUT_LIKE) + 2.0f*Max(0.0f, COOP_CUT_NEAR - d) + 0.25f*Max(0.0f, d - COOP_CUT_FAR);
	seen = 1.0f;
	for(int a = 1; a < p.tracks; a++){
		CVector2D ab(p.at[a][km].x - p.at[0][km].x, p.at[a][km].y - p.at[0][km].y), am(m.x - p.at[0][km].x, m.y - p.at[0][km].y);
		float len = ab.Magnitude(), along = len > 0.01f ? (am.x*ab.x + am.y*ab.y)/len : 0.0f;
		if(len < COOP_CUT_TALK && along > 0.0f && along < len && Abs(am.x*ab.y - am.y*ab.x)/len < 0.6f) score += 2.0f;
	}
	if(!p.haveCam) return score;
	float side;
	seen = SeenShare(p, s, m, side);
	score += COOP_CUT_SEEN*(1.0f - seen);
	if(seen > 0.0f && side < COOP_CUT_THIRD) score += 0.5f;
	float tl = Flat(m, p.cam[km]), ll = Flat(s.middle, p.cam[km]);
	if(tl < ll - 0.5f) score += 1.0f;
	if(tl > 2.5f*ll && tl > ll + 4.0f) score += 1.5f;
	return score;
}
// in a close-up, any part of a body nearer the lens than the lead would fill the frame
static bool
FillsFrame(const CutPlan &p, const CutShot &s, const CVector &m)
{
	for(int k = s.k0; k <= s.k1; k += 3){
		float x, y;
		if(Flat(m, p.cam[k]) < Flat(p.at[0][k], p.cam[k]) - 0.3f && CutsceneInFrame(p, k, m + CVector(0.0f, 0.0f, COOP_CUT_CHEST), x, y)
			&& Abs(x) < 1.5f) return true;
	}
	return false;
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
// a mark the plan weighs, and what each shot makes of it
struct CutSpot {
	CVector at;
	float cost;	// in the shot it was found for: which of them to keep
};
struct CutChoice {
	float cost;
	char mode;	// 's' shown on it, 'a' hidden
	const char *why;	// hidden: why
};
static CutSpot cutSpots[COOP_CUT_SPOTS];
static int cutSpotsN;
static const float cutRings[] = { 1.8f, 1.4f, 2.2f, 2.5f, 1.2f, 1.0f, 3.0f, 3.6f, 4.5f, 6.0f };
static CutSpot cutTries[ARRAY_SIZE(cutRings)*COOP_CUT_RINGS + COOP_CUT_KNOWN];
static float cutBest[2][COOP_CUT_SPOTS + 1];	// the least a chain to each mark costs: this shot's and the one before's
static CutChoice cutChoice[COOP_CUT_SHOTS][COOP_CUT_SPOTS + 1];	// the last: the walk beside the lead
static int16 cutFrom[COOP_CUT_SHOTS][COOP_CUT_SPOTS + 1];	// the best way to a shot's mark: the mark in the shot before
static uint8 cutClear[COOP_CUT_SPOTS][COOP_CUT_SPOTS];	// SpotsClear: 0 not asked, 1 clear, 2 not
static int cutNoGround, cutNoRoom, cutNoProp, cutNoWall;	// marks turned down over the scene, by why (the plan's log)

static bool
SpotApart(const CVector &m)
{
	for(int i = 0; i < cutSpotsN; i++) if(Flat(cutSpots[i].at, m) < COOP_CUT_APART && Abs(cutSpots[i].at.z - m.z) < COOP_CUT_STEP) return false;
	return true;
}
static int
CompareSpot(const void *a, const void *b)
{
	return CompareFloat(&((const CutSpot *)a)->cost, &((const CutSpot *)b)->cost);
}
static bool
InProp(const CVector &m)
{
	for(int q = 0; q < cutPropsN; q++) if(PropGap(cutProps[q], m) < COOP_CUT_BODY) return true;
	return false;
}
// a shot's best marks added to the scene's: rings round the lead's middle in it, then where the actors stood
static void
FindSpots(CutFollow &f, const CutShot &s)
{
	const CutPlan &p = cutPlan;
	int km = (s.k0 + s.k1)/2;
	CVector away(1.0f, 0.0f, 0.0f);
	if(p.haveCam && Flat(s.middle, p.cam[km]) > 0.01f){
		away = CVector(s.middle.x - p.cam[km].x, s.middle.y - p.cam[km].y, 0.0f);
		away.Normalise();
		away = CVector(-away.y, away.x, 0.0f);
	}
	CutSpot *tries = cutTries;
	int n = 0, good = 0;
	for(float r : cutRings)
		for(int i = 0; i < COOP_CUT_RINGS; i++){
			float turn = ((i + 1)/2)*(2.0f*PI/COOP_CUT_RINGS)*(i & 1 ? 1.0f : -1.0f);
			tries[n++].at = s.middle + CVector(away.x*Cos(turn) - away.y*Sin(turn), away.x*Sin(turn) + away.y*Cos(turn), 0.0f)*r;
		}
	for(int k = 0; k < f.knownN; k++) tries[n++].at = f.known[k];
	for(int i = 0; i < n; i++){
		CVector m(tries[i].at.x, tries[i].at.y, s.middle.z);
		bool solid;
		float d = Flat(m, s.middle), seen;
		if(d < COOP_CUT_ROOM || d > COOP_CUT_KNOWN_MOST) continue;
		if(!Ground(f, m, &solid)){
			cutNoGround++;
			continue;
		}
		if(!MarkFree(p, s.k0, s.k1, m, 0, true)){
			cutNoRoom++;
			continue;
		}
		if(InProp(m)){
			cutNoProp++;
			continue;
		}
		if(!WayClear(s.middle, m)
			|| (solid && CWorld::TestSphereAgainstWorld(m + CVector(0.0f, 0.0f, 0.9f), 0.3f, nil, true, true, false, true, true, false))){
			cutNoWall++;
			continue;
		}
		tries[good].at = m;
		tries[good++].cost = MarkScore(p, s, m, seen);
	}
	qsort(tries, good, sizeof(CutSpot), CompareSpot);
	for(int i = 0, took = 0; i < good && took < COOP_CUT_SHOT_SPOTS && cutSpotsN < COOP_CUT_SPOTS; i++){
		if(!SpotApart(tries[i].at)) continue;
		cutSpots[cutSpotsN++] = tries[i];
		took++;
	}
}
// what a shot makes of a mark: shown on it at its score, or hidden where it would be in the way
static CutChoice
WeighSpot(const CutPlan &p, const CutShot &s, const CVector &m)
{
	CutChoice c = { 0.0f, 'a', nil };
	float weight = Clamp((s.t1 - s.t0)/COOP_CUT_WEIGH, 0.3f, 3.0f), seen, side, d = Flat(m, s.middle);
	bool far = d > COOP_CUT_SEEN_MOST || (d > COOP_CUT_KNOWN_MOST && (!p.haveCam || SeenShare(p, s, m, side) < COOP_CUT_SEEN_SOME));
	if(far || Abs(m.z - s.middle.z) > 1.0f || !WayClear(s.middle, m)){
		c.why = "the scene is away from its mark";
		c.cost = weight*(s.closeUp ? COOP_CUT_HIDDEN_CLOSE : COOP_CUT_GONE);
		return c;
	}
	if(!MarkFree(p, s.k0, s.k1, m, 0, true) || (s.closeUp && FillsFrame(p, s, m))){
		c.why = "in the shot's way";
		c.cost = weight*(s.closeUp ? COOP_CUT_HIDDEN_CLOSE : COOP_CUT_HIDDEN);
		return c;
	}
	c.mode = 's';
	c.cost = weight*MarkScore(p, s, m, seen);
	if(s.closeUp) c.cost = 0.0f;	// it stays where it is, in the frame's corner or out of it
	return c;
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
		CVector w = WalkPoint(cutPlan, k, k0, k1, side);
		if(!Ground(f, w, nil) || !MarkFree(cutPlan, k, k, w, 1, true)) return k - 1;
	}
	return k1;
}

// its place in a shot at sample k: its mark, or beside the lead
static CVector
PlaceAt(const CutPlan &p, const CutShot &s, bool walks, const CVector &mark, int k)
{
	return walks ? WalkPoint(p, Min(k, s.walkEnd), s.k0, s.k1, s.side) : mark;
}
// it can go on foot from where the shot before left it to its place in this one: on ground, past the props and the actors, clear of the
// lens, there before the shot ends. The walls are left to the caller (slow)
static bool
WalkInOk(const CutFollow &f, const CutShot &s, bool walks, const CVector &mark, const CVector &from)
{
	const CutPlan &p = cutPlan;
	CVector off = from - PlaceAt(p, s, walks, mark, s.k0);
	off.z = 0.0f;
	float d = off.Magnitude();
	int steps = (int)(d/(COOP_CUT_WALK*COOP_CUT_RATE)) + 1;
	if(s.k0 + steps > s.k1 || Abs(from.z - PlaceAt(p, s, walks, mark, s.k0).z) > 1.0f) return false;
	for(int i = 0; i <= steps; i++){
		int k = s.k0 + i;
		CVector at = PlaceAt(p, s, walks, mark, k) + off*(1.0f - (float)i/steps);
		for(int j = 0; j < p.tracks; j++) if(Flat(at, p.at[j][k]) < COOP_CUT_ROOM_PASS) return false;
		if(p.haveCam && Flat(at, p.cam[k]) < COOP_CUT_LENS) return false;
		if(i % 3 == 0 && (!Ground(f, at, nil) || InProp(at))) return false;
	}
	return true;
}

// what a shot asks for before any mark is chosen: nothing (the lead rides through it), a walk beside the lead (it goes a way), or a mark
static void
ReadShot(CutFollow &f, CutShot &s)
{
	const CutPlan &p = cutPlan;
	int k0 = Clamp((int)(s.t0/COOP_CUT_RATE + 0.5f), 0, p.samples - 1), k1 = Clamp((int)(s.t1/COOP_CUT_RATE), k0, p.samples - 1);
	int seated = 0;
	float close = 0.0f, travel = 0.0f;
	s.middle = CVector(0.0f, 0.0f, 0.0f);
	for(int k = k0; k <= k1; k++){
		seated += p.seated[0][k];
		s.middle += p.at[0][k];
		travel = Max(travel, Flat(p.at[0][k], p.at[0][k0]));
		if(p.haveCam) close += 2.0f*(p.look[k] - p.cam[k]).Magnitude()*tanf(DEGTORAD(p.fov[k])*0.5f);
	}
	s.middle = s.middle*(1.0f/(k1 - k0 + 1));
	s.k0 = k0;
	s.k1 = s.walkEnd = k1;
	s.mode = 's';
	s.why = nil;
	s.closeUp = p.haveCam && close/(k1 - k0 + 1) < COOP_CUT_CLOSE;
	if(2*seated > k1 - k0 + 1 && travel > COOP_CUT_TRAVEL){	// sat at a desk or on a seat it is stood beside
		s.mode = 'a';
		s.why = "the lead rides";
		return;
	}
	if(s.closeUp || travel <= COOP_CUT_TRAVEL) return;
	float far = 1.0f;	// the side away from the camera first: the lead stays in front
	if(p.haveCam){
		CVector l = WalkPoint(p, k0, k0, k1, 1.0f), r = WalkPoint(p, k0, k0, k1, -1.0f);
		far = (l - p.cam[k0]).Magnitude() >= (r - p.cam[k0]).Magnitude() ? 1.0f : -1.0f;
	}
	int most = k0 + (int)(COOP_CUT_WALK_MOST*(k1 - k0));	// stopping for the shot's end tail is fine (the lead has stopped too)
	for(float side : { far, -far, 0.0f }){
		int end = WalkOk(f, k0, k1, side);
		if(end < most || (s.mode == 'w' && end <= s.walkEnd)) continue;
		s.mode = 'w';
		s.side = side;
		s.walkEnd = end;
	}
}
// between two marks no wall stands (asked once a pair)
static bool
SpotsClear(int a, int b)
{
	uint8 &k = cutClear[Min(a, b)][Max(a, b)];
	if(!k) k = WayClear(cutSpots[a].at, cutSpots[b].at) ? 1 : 2;
	return k == 1;
}
// from place q of shot i - 1 to place j of shot i (cutSpotsN: the walk beside the lead): what the cut costs, asked only as far as it can
// stay under `most`; walks: it goes there on foot
static float
MoveCost(const CutFollow &f, int i, int q, int j, float most, bool &walks)
{
	const CutPlan &p = cutPlan;
	const CutShot &a = p.shot[i - 1], &b = p.shot[i];
	const CutChoice &ca = cutChoice[i - 1][q], &cb = cutChoice[i][j];
	CVector from = PlaceAt(p, a, q == cutSpotsN, cutSpots[Min(q, COOP_CUT_SPOTS - 1)].at, a.k1);
	const CVector &mark = cutSpots[Min(j, COOP_CUT_SPOTS - 1)].at;
	CVector to = PlaceAt(p, b, j == cutSpotsN, mark, b.k0);
	float d = Flat(from, to), pop = ca.mode == 'a' && cb.mode != 'a' ? COOP_CUT_POP : 0.0f;
	float walk = (Flat(a.middle, b.middle) > 1.0f ? COOP_CUT_MOVE_ALONG : COOP_CUT_MOVE_WALK) + COOP_CUT_MOVE_METRE*d;
	bool gone = ca.mode == 'a' && a.t1 - a.t0 > COOP_CUT_AWAY;	// out of sight that long: it may have gone anywhere meanwhile
	float jump = gone || Flat(a.middle, b.middle) > COOP_CUT_MOST ? COOP_CUT_MOVE_SCENE : COOP_CUT_MOVE_JUMP;
	walks = false;
	if(d < 0.05f) return pop;
	if(cb.mode == 'a' || walk >= jump || pop + walk >= most) return pop + jump;
	walks = WalkInOk(f, b, j == cutSpotsN, mark, from) && (q < cutSpotsN && j < cutSpotsN ? SpotsClear(q, j) : WayClear(from, to));
	return pop + (walks ? walk : jump);
}
// the scene's marks: the chain of them over its shots that costs the least, the shots' own costs and the moves between them together
static void
ChooseMarks(CutFollow &f)
{
	CutPlan &p = cutPlan;
	auto first = [&](int i){	// a ride has the one place, a shot the lead walks through has every mark and the walk
		return p.shot[i].mode == 'a' ? cutSpotsN : 0;
	};
	auto end = [&](int i){
		return p.shot[i].mode == 's' ? cutSpotsN : cutSpotsN + 1;
	};
	bool walks;
	memset(cutClear, 0, sizeof(cutClear));
	for(int i = 0; i < p.shots; i++){
		const CutShot &s = p.shot[i];
		for(int j = first(i); j < end(i); j++){
			CutChoice &c = cutChoice[i][j];
			if(j < cutSpotsN) c = WeighSpot(p, s, cutSpots[j].at);
			else c = { s.mode == 'w' ? COOP_CUT_STROLL : 0.0f, s.mode, s.why };
			cutBest[i & 1][j] = c.cost;
			if(!i) continue;
			bool apart = s.mode == 'a' || p.shot[i - 1].mode == 'a';	// a ride between: it may be anywhere after it
			float least = 1e9f;
			for(int pass = 0; pass < 2; pass++)	// staying on its mark first: most moves then need no look
				for(int q = first(i - 1); q < end(i - 1); q++){
					if((q == j) == (pass == 1)) continue;
					float cost = cutBest[(i - 1) & 1][q];
					if(cost >= least) continue;
					if(!apart) cost += MoveCost(f, i, q, j, least - cost, walks);
					if(cost >= least) continue;
					least = cost;
					cutFrom[i][j] = (int16)q;
				}
			cutBest[i & 1][j] += least;
		}
	}
	int last = p.shots - 1, j = first(last);
	for(int q = j + 1; q < end(last); q++) if(cutBest[last & 1][q] < cutBest[last & 1][j]) j = q;
	for(int i = last; i >= 0; i--){
		CutShot &s = p.shot[i];
		int from = i ? cutFrom[i][j] : 0;
		s.walkIn = false;
		if(i && s.mode != 'a' && p.shot[i - 1].mode != 'a'){
			const CutShot &b = p.shot[i - 1];
			MoveCost(f, i, from, j, 1e9f, s.walkIn);
			s.from = PlaceAt(p, b, from == cutSpotsN, cutSpots[Min(from, COOP_CUT_SPOTS - 1)].at, b.k1);
		}
		if(j < cutSpotsN){
			s.mode = cutChoice[i][j].mode;
			s.why = cutChoice[i][j].why;
			s.mark = cutSpots[j].at;
			s.heading = HeadingTo(s.mark, ActorsMiddle(p, (s.k0 + s.k1)/2, s.mark));
		}
		j = from;
	}
}
static void
PlanShots(CutFollow &f)
{
	CutPlan &p = cutPlan;
	const char *scene = CCutsceneMgr::ms_cutsceneName;
	cutSpotsN = cutNoGround = cutNoRoom = cutNoProp = cutNoWall = 0;
	for(int i = 0; i < p.shots; i++) ReadShot(f, p.shot[i]);
	for(int i = 0; i < p.shots; i++){
		const CutShot &s = p.shot[i];
		if(s.mode == 's' && !s.closeUp) FindSpots(f, s);
		if(s.mode != 'w') continue;
		for(int k : { s.k0, s.walkEnd }){	// it can stay where a walk leaves it, or wait where one starts
			CVector w = WalkPoint(p, k, s.k0, s.k1, s.side);
			if(cutSpotsN < COOP_CUT_SPOTS && Ground(f, w, nil)) cutSpots[cutSpotsN++].at = w;
		}
	}
	if(cutSpotsN) ChooseMarks(f);
	else for(int i = 0; i < p.shots; i++){
		if(p.shot[i].mode != 's') continue;
		p.shot[i].mode = 'a';
		p.shot[i].why = "no mark in the scene";
	}
	printf("[COOP] cutscene follower plan %.8s: %d marks weighed; turned down: off the ground %d, in the way %d, in a prop %d,"
		" behind a wall %d\n", scene, cutSpotsN, cutNoGround, cutNoRoom, cutNoProp, cutNoWall);
	for(int i = 0; i < p.shots; i++){
		CutShot &s = p.shot[i];
		for(const CoopCutOverride *o = gameCutOverrides; o->scene; o++){
			if(strcmp(o->scene, scene) || o->shot != i) continue;
			s.mode = o->mode;
			s.mark = CVector(o->x, o->y, o->z);
			s.heading = o->heading;
			s.why = "planned by hand";
			s.walkIn = false;
		}
		char what[96], in[40] = "";
		if(s.walkIn && s.mode != 'a') snprintf(in, sizeof(in), ", on foot from %.1f %.1f", s.from.x, s.from.y);
		if(s.mode == 's') snprintf(what, sizeof(what), "stand %.1f %.1f %.1f %.0f", s.mark.x, s.mark.y, s.mark.z, RADTODEG(s.heading));
		else if(s.mode == 'w')
			snprintf(what, sizeof(what), "walk side %s to %.1f", s.side > 0.0f ? "L" : s.side < 0.0f ? "R" : "behind", s.walkEnd*COOP_CUT_RATE);
		else snprintf(what, sizeof(what), "absent (%s)", s.why);
		float side, best = 0.0f, seen = s.mode == 's' ? SeenShare(p, s, s.mark, side) : 0.0f;
		for(int q = 0; q < cutSpotsN; q++) if(WeighSpot(p, s, cutSpots[q].at).mode == 's') best = Max(best, SeenShare(p, s, cutSpots[q].at, side));
		printf("[COOP] cutscene follower plan %.8s shot %d %.1f-%.1f: %s%s; seen %.2f of %.2f%s\n", scene, i, s.t0, s.t1, what, in, seen, best,
			s.closeUp ? ", a close-up" : "");
	}
}

// the scene read whole: its actors' paths, its camera and shots, then each shot's plan. No track for the lead: nothing planned
static void
Plan(CutFollow &f)
{
	CutPlan &p = cutPlan;
	cutPropsN = 0;
	bool packed;
	float now, length = 0.0f;
	f.planned = true;
	p.samples = p.tracks = p.shots = 0;
	GameNeedCollision(f.leadSeen);	// both games must find the same floors and walls: the host's were not in yet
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
		else if(cutPropsN < COOP_CUT_ACTORS && o->bIsVisible && o->GetColModel() && o->GetBoundRadius() <= COOP_CUT_PROP
			&& PropGap(o, CVector(lp.pos.x, lp.pos.y, lp.feetZ)) > 0.0f) cutProps[cutPropsN++] = o;
	}
	PlanKnown(f);
	PlanCamera(p, length);
	printf("[COOP] cutscene follower plan %.8s: %.1f s, %d actors, %d shots%s, %d floor points\n", CCutsceneMgr::ms_cutsceneName, length,
		p.tracks, p.shots, p.haveCam ? "" : " (no camera path: one shot)", f.knownN);
	PlanShots(f);
}

static int
ShotAt(const CutPlan &p, float t)
{
	int i = 0;
	while(i + 1 < p.shots && t >= p.shot[i].t1) i++;
	return i;
}
// who speaks: the actor whose jaw moves the most, kept a while after its line (pauses, a short answer)
static void
Listen(CutFollow &f, float dt)
{
	const CutPlan &p = cutPlan;
	int most = -1;
	for(int j = 0; j < p.tracks; j++){
		CVector jaw[2];
		if(!InScene(p.actor[j], p.actorRef[j]) || !GameJaw(p.actor[j], jaw)){
			f.jawKnown[j] = false;
			f.talk[j] = 0.0f;
			continue;
		}
		float rate = f.jawKnown[j] ? ((jaw[0] - f.jaw[j][0]).Magnitude() + (jaw[1] - f.jaw[j][1]).Magnitude())/dt : 0.0f;
		f.talk[j] += (Min(rate, 5.0f) - f.talk[j])*Min(1.0f, 4.0f*dt);
		f.jaw[j][0] = jaw[0];
		f.jaw[j][1] = jaw[1];
		f.jawKnown[j] = true;
		if(f.talk[j] > COOP_CUT_JAW && (most < 0 || f.talk[j] > f.talk[most])) most = j;
	}
	int now = f.speaker - 1;
	if(now >= 0 && f.talk[now] > COOP_CUT_JAW) f.speakTill = f.clock + COOP_CUT_JAW_HOLD;
	if(most >= 0 && most != now && (now < 0 || f.talk[most] > COOP_CUT_JAW_OVER*f.talk[now])){
		f.speaker = most + 1;
		f.speakTill = f.clock + COOP_CUT_JAW_HOLD;
		printf("[COOP] cutscene follower at %.1f: actor %d speaks (jaw %.2f)\n", CCutsceneMgr::GetCutsceneTimeInMilleseconds()/1000.0f, most,
			f.talk[most]);
	}else if(now >= 0 && f.clock > f.speakTill) f.speaker = 0;
}
// what it attends to from `from`: whoever speaks, else the actors' middle
static CVector
Attention(const CutFollow &f, int k, const CVector &from)
{
	return f.speaker ? cutPlan.at[f.speaker - 1][k] : ActorsMiddle(cutPlan, k, from);
}
// at a cut: what it has to walk to its place (`at`), none where the plan puts it there
static void
StartShot(CutFollow &f, const CutShot &s, const CVector &at)
{
	f.join = s.walkIn ? s.from - at : CVector(0.0f, 0.0f, 0.0f);
	f.join.z = 0.0f;
}
// that way walked on for a step
static void
WalkOn(CutFollow &f, float dt)
{
	float d = f.join.Magnitude();
	f.join = d > COOP_CUT_WALK*dt ? f.join*(1.0f - COOP_CUT_WALK*dt/d) : CVector(0.0f, 0.0f, 0.0f);
}
// standing: walked to its mark or put on it where the plan moves it, else it stands on through the cut; it turns only when what it
// attends to has been well round it for a while (the head does the rest)
static void
StandFrame(CutFollow &f, const CutShot &s, int k, bool cut, float dt)
{
	if(cut) StartShot(f, s, s.mark);
	if(f.join.Magnitude() > 0.01f){
		if(f.hidden) f.heading = HeadingTo(f.join, CVector(0.0f, 0.0f, 0.0f));
		Turn(f, HeadingTo(f.join, CVector(0.0f, 0.0f, 0.0f)), COOP_CUT_TURN_WALK, dt);
		WalkOn(f, dt);
		CVector at = s.mark + f.join;
		if(!Ground(f, at, nil)) at.z = s.mark.z;
		f.pos = CVector(at.x, at.y, at.z + f.footOffset);
		f.aimOff = 0.0f;
		SetGait(f, 1, COOP_CUT_WALK);
		return;
	}
	bool put = f.hidden || Flat(f.pos, s.mark) > 0.05f;
	f.pos = CVector(s.mark.x, s.mark.y, s.mark.z + f.footOffset);
	if(put){
		f.heading = f.faceHeading = s.heading;
		f.aimOff = 0.0f;
		SetGait(f, 0, 0.0f);
		return;
	}
	if(f.gait){	// a walk ended on this mark
		SetGait(f, 0, 0.0f);
		f.faceHeading = s.heading;
	}
	float want = HeadingTo(s.mark, Attention(f, k, s.mark));
	f.aimOff = Abs(CGeneral::LimitRadianAngle(want - f.faceHeading)) > COOP_CUT_AIM ? f.aimOff + dt : 0.0f;
	if(f.aimOff > COOP_CUT_AIM_WAIT && f.clock >= f.aimNext){
		f.faceHeading = want;
		f.aimOff = 0.0f;
		f.aimNext = f.clock + COOP_CUT_AIM_REST;
	}
	Turn(f, f.faceHeading, COOP_CUT_TURN_STAND, dt);
}
// walking: where the plan has it beside the lead at this moment, turned along its way, the walk or the run played at its pace
static void
WalkFrame(CutFollow &f, const CutShot &s, float t, bool cut, float dt)
{
	const CutPlan &p = cutPlan;
	int k0 = Clamp((int)(s.t0/COOP_CUT_RATE + 0.5f), 0, p.samples - 1), k1 = Clamp((int)(s.t1/COOP_CUT_RATE), k0, p.samples - 1);
	float u = t/COOP_CUT_RATE;
	int k = Clamp((int)u, k0, s.walkEnd), kn = Min(k + 1, s.walkEnd);
	u = Clamp(u - k, 0.0f, 1.0f);
	CVector w = WalkPoint(p, k, k0, k1, s.side)*(1.0f - u) + WalkPoint(p, kn, k0, k1, s.side)*u;
	if(cut) StartShot(f, s, w);
	WalkOn(f, dt);
	w += f.join;
	if(!Ground(f, w, nil)) w.z = p.at[0][k].z;
	CVector way = WalkPoint(p, Min(k + 3, s.walkEnd), k0, k1, s.side) - WalkPoint(p, k, k0, k1, s.side);
	if(f.join.Magnitude() > 0.01f) way -= f.join*(3.0f*COOP_CUT_WALK*COOP_CUT_RATE/f.join.Magnitude());	// and to its place there
	bool put = f.hidden || (cut && !s.walkIn);
	float speed = put ? 0.0f : Flat(w, f.pos)/dt;
	if(put) f.heading = HeadingTo(p.at[0][k], p.at[0][kn]);
	if(Flat(way, CVector(0.0f, 0.0f, 0.0f)) > 0.05f) Turn(f, Atan2(-way.x, way.y), COOP_CUT_TURN_WALK, dt);
	f.pos = CVector(w.x, w.y, w.z + f.footOffset);
	SetGait(f, speed < 0.3f ? 0 : speed > 3.0f ? 2 : 1, speed);
}

// standing, the head follows whoever speaks; in a silence it looks at the actors' middle mostly, now and then off to one side, each look
// held 2-5 s. Reached at about 90 deg/s, eased; within 50 deg of the body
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
		float at = RADTODEG(CGeneral::LimitRadianAngle(HeadingTo(body, Attention(f, k, body)) - f.heading));
		want = Clamp(f.headWant && !f.speaker ? f.headWant : at, -COOP_CUT_HEAD, COOP_CUT_HEAD);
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
	if(!cutPlan.samples){
		Hide(f, "the scene's anims could not be read");
		return;
	}
	float t = CCutsceneMgr::GetCutsceneTimeInMilleseconds()/1000.0f;
	int i = ShotAt(cutPlan, t);
	const CutShot &s = cutPlan.shot[i];
	bool cut = i != f.shotNow;
	f.shotNow = i;
	Listen(f, dt);
	if(s.mode == 'a'){
		Hide(f, s.why);
		return;
	}
	// a car the lead was put in drives by its own anim, which the plan does not see: at a cut the lead is far from its planned place
	if(cut) f.leadGone = Flat(lp.pos, cutPlan.at[0][Clamp((int)(t/COOP_CUT_RATE), 0, cutPlan.samples - 1)]) > COOP_CUT_TRAVEL;
	if(f.leadGone){
		Hide(f, "the lead rode off");
		return;
	}
	if(s.mode == 's') StandFrame(f, s, Clamp((int)(t/COOP_CUT_RATE), 0, cutPlan.samples - 1), cut, dt);
	else WalkFrame(f, s, t, cut, dt);
	Idles(f);
	Apply(f);
	Head(f, s, Clamp((int)(t/COOP_CUT_RATE), 0, cutPlan.samples - 1), dt);
}
