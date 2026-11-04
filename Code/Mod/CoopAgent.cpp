// Crysis Coop: the AI companion (see CoopAgent.h).
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")

#include "StdAfx.h"
#include <StringUtils.h>
#include "CoopAgent.h"
#include "project.h"
#include "CoopAI.h"
#include "Game.h"
#include "GameActions.h"
#include "GameRules.h"
#include "CoopSave.h"
#include "CoopRevive.h"
#include "CoopProps.h"
#include "HUD/HUD.h"
#include "OffHand.h"
#include "Item.h"
#include "AmmoPickup.h"
#include "WeaponSystem.h"
#include "Projectile.h"
#include "IPlayerInput.h"
#include "Player.h"
#include "NanoSuit.h"
#include "VehicleMovementBase.h"
#include "IVehicleSystem.h"
#include "IViewSystem.h"
#include "IItemSystem.h"
#include "IWeapon.h"
#include "IWorldQuery.h"
#include "ILevelSystem.h"
#include "I3DEngine.h"
#include "INetworkService.h"
#include "ISurfaceType.h"

#include <algorithm>
#include <deque>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <vector>

extern void* g_hInst;
HHOOK CoopHookWindowsOf(DWORD threadId);    // GameDll.cpp
bool CoopEncodeJpeg(const unsigned char* rgb, int width, int height, int quality, std::vector<unsigned char>& out);    // CoopJpeg.cpp

namespace
{
	ICVar* s_pCompanion = 0;     // host: the menu's "AI companion"
	ICVar* s_pAgent = 0;         // this game is the companion
	ICVar* s_pPort = 0;          // the companion's bridge port
	ICVar* s_pJoin = 0;          // the companion joins 127.0.0.1:<this>
	ICVar* s_pFps = 0;           // the companion's frame limit
	ICVar* s_pParent = 0;        // the host's process: the companion ends with it
	ICVar* s_pName = 0;          // the companion's player name
	ICVar* s_pFrameLog = 0;      // testing: this game's frames a second in the log
	ICVar* s_pNoCover = 0;       // testing: the companion asks for no cover

	const char* const COMPANION_SETTINGS =
		// a light game: small, silent, simple; it needs no more to play
		" +sys_spec 1 +r_Width 800 +r_Height 450 +r_Fullscreen 0 +s_SoundEnable 0 +s_MusicEnable 0"
		" +e_ViewDistRatio 40 +e_ViewDistRatioVegetation 30 +e_Particles 0 +r_TexResolution 2"
		" +coop_test_free_cursor 1"
		// no microphone: the voice chat opened it, and Windows' "microphone
		// in use" icon came and went in the host's taskbar
		" +cl_voice_recording 0 +net_enable_voice_chat 0";

	float Now() { return gEnv->pTimer->GetAsyncCurTime(); }
	// (Now() goes back by the length of a long frame, a level load's: this one does not)
	float RealNow() { return gEnv->pTimer->GetAsyncTime().GetSeconds(); }

	CPlayer* LocalPlayer()
	{
		IActor* pActor = g_pGame ? g_pGame->GetIGameFramework()->GetClientActor() : 0;
		return pActor && static_cast<CActor*>(pActor)->GetActorClass() == CPlayer::GetActorClassType() ? static_cast<CPlayer*>(pActor) : 0;
	}

	IActor* ActorOf(EntityId id)
	{
		return id ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id) : 0;
	}

	// testing: env COOP_TEST_OLD_NAMES=1 = the first actor of a name, dead or
	// alive, and no enemy by its shots alone (as before 2026-11-03)
	bool OldNames()
	{
		static const bool s_old = getenv("COOP_TEST_OLD_NAMES") != 0;
		return s_old;
	}

	IActor* ActorByName(const char* name)
	{
		IEntity* pEntity = name && name[0] ? gEnv->pEntitySystem->FindEntityByName(name) : 0;
		IActor* pActor = pEntity ? ActorOf(pEntity->GetId()) : 0;
		// (a respawn takes a dead one's name: the living one of that name - the
		// host's cover search hid the companion from a body)
		if (pActor && pActor->GetHealth() <= 0 && !pActor->IsPlayer() && !OldNames())
		{
			IEntityItPtr pIt = gEnv->pEntitySystem->GetEntityIterator();
			pIt->MoveFirst();
			while (IEntity* pOther = pIt->Next())
				if (!strcmp(pOther->GetName(), name))
					if (IActor* pAlive = ActorOf(pOther->GetId()))
						if (pAlive->GetHealth() > 0)
							return pAlive;
		}
		return pActor;
	}

	const char* NameOf(EntityId id)
	{
		IEntity* pEntity = id ? gEnv->pEntitySystem->GetEntity(id) : 0;
		return pEntity ? pEntity->GetName() : "";
	}

	bool IsDown(IActor* pActor)
	{
		return pActor && pActor->IsPlayer() && pActor->GetHealth() <= 0 && static_cast<CActor*>(pActor)->GetSpectatorMode() == 0;
	}

	bool InGame(IActor* pActor)
	{
		return pActor && static_cast<CActor*>(pActor)->GetSpectatorMode() == 0;
	}

	// the host: the other player who was there first... in this game the
	// server's own player is the one with channel 0 on the server; a client
	// knows it from the mirrored host id, or takes the first other player
	IActor* HostPlayer()
	{
		IActor* pLocal = g_pGame->GetIGameFramework()->GetClientActor();
		IActor* pFirst = 0;
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (!pActor->IsPlayer() || pActor == pLocal)
				continue;
			if (pActor->GetEntityId() == CoopAI::HostPlayerId())
				return pActor;
			if (!pFirst)
				pFirst = pActor;
		}
		return pFirst;
	}

	float Yaw(const Vec3& d) { return atan2_tpl(-d.x, d.y); }
	float Dist2D(const Vec3& a, const Vec3& b) { return sqrt_tpl((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
	float Pitch(const Vec3& d) { return atan2_tpl(d.z, sqrt_tpl(d.x * d.x + d.y * d.y)); }
	float Wrap(float a)
	{
		while (a > gf_PI) a -= gf_PI2;
		while (a < -gf_PI) a += gf_PI2;
		return a;
	}

	void ViewAngles(CPlayer* pPlayer, float& yaw, float& pitch)
	{
		const Vec3 f = pPlayer->GetViewRotation().GetColumn1();
		yaw = Yaw(f);
		pitch = asin_tpl(clamp_tpl(f.z, -1.0f, 1.0f));
	}

	Vec3 EyePos(IActor* pActor)
	{
		SMovementState state;
		if (IMovementController* pMC = pActor->GetMovementController())
		{
			pMC->GetMovementState(state);
			return state.eyePosition;
		}
		return pActor->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.6f);
	}

	// the mounted gun (a ShiTen on the ground, a level's machine gun nest)
	// one stands behind; 0 for anyone else
	// (the gun he holds; or one right at him: in a joined game a soldier's
	// use of a level's mounted gun is the server's, his current item here
	// may say nothing of it. Looked up once a second per soldier)
	IEntity* MountedGunOf(IActor* pActor)
	{
		if (!pActor)
			return 0;
		IItem* pItem = pActor->GetCurrentItem();
		if (pItem && static_cast<CItem*>(pItem)->IsMounted())
			return pItem->GetEntity();
		struct SNear { EntityId gun; float at; };
		static std::map<EntityId, SNear> s_near;
		const float now = gEnv->pTimer->GetCurrTime();
		SNear& n = s_near[pActor->GetEntityId()];
		if (now - n.at > 1.0f || now < n.at)
		{
			n.at = now;
			n.gun = 0;
			const Vec3 at = pActor->GetEntity()->GetWorldPos();
			IPhysicalEntity** pList = 0;
			const int count = gEnv->pPhysicalWorld->GetEntitiesInBox(at - Vec3(1.6f, 1.6f, 0.5f), at + Vec3(1.6f, 1.6f, 2.2f), pList,
				ent_static | ent_rigid | ent_sleeping_rigid);
			IItemSystem* pItems = g_pGame->GetIGameFramework()->GetIItemSystem();
			for (int i = 0; i < count && !n.gun; ++i)
				if (IEntity* pEntity = gEnv->pEntitySystem->GetEntityFromPhysics(pList[i]))
					if (IItem* pNear = pItems->GetItem(pEntity->GetId()))
					{
						// (his: a gun on the ground, not a vehicle's (those have a
						// parent), not another one's, and he behind it, where its
						// user stands: CItem::CanUse's test)
						CItem* pGun = static_cast<CItem*>(pNear);
						if (!pGun->IsMounted() || pEntity->GetParent())
							continue;
						const EntityId owner = pGun->GetOwnerId();
						if (owner && owner != pActor->GetEntityId())
							continue;
						Vec3 back = at - pEntity->GetWorldPos();
						back.z = 0.0f;
						if (owner == pActor->GetEntityId() || (back.GetLength() < 1.4f && back.Dot(pGun->GetMountedDir()) < 0.0f))
							n.gun = pEntity->GetId();
					}
		}
		return n.gun ? gEnv->pEntitySystem->GetEntity(n.gun) : 0;
	}

	// the head: its bone when it has one inside its box (a soldier's box
	// reaches forward with his arms: the top of the box's middle column was
	// beside his face, the shots passed it), else the top of the box
	Vec3 HeadPoint(IEntity* pEntity)
	{
		AABB box;
		pEntity->GetWorldBounds(box);
		const Vec3 c = box.GetCenter();
		Vec3 head(c.x, c.y, box.max.z - 0.15f);
		ICharacterInstance* pChar = pEntity->GetCharacter(0);
		if (ISkeletonPose* pPose = pChar && !box.IsEmpty() ? pChar->GetISkeletonPose() : 0)
		{
			const int16 h = pPose->GetJointIDByName("Bip01 Head");
			if (h >= 0)
			{
				const Vec3 bone = pEntity->GetSlotWorldTM(0) * pPose->GetAbsJointByID(h).t;
				AABB grown = box;
				grown.Expand(Vec3(0.3f, 0.3f, 0.3f));
				if (grown.IsContainPoint(bone))
					head = bone;
			}
		}
		return head;
	}

	// where to aim at a body: a little above the middle of its box
	Vec3 AimPoint(IEntity* pEntity)
	{
		AABB box;
		pEntity->GetWorldBounds(box);
		Vec3 c = box.GetCenter();
		c.z += (box.max.z - box.min.z) * 0.18f;
		// one at a vehicle's gun: the head, over the side (at his chest the
		// shots went into the truck: 10 of 12 hits, its armor took them, no
		// soldier killed in 20 fights at the bridge); one behind a mounted gun
		// the same (the gun's shield and body stand before his chest)
		IActor* pActor = g_pGame ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(pEntity->GetId()) : 0;
		if (pActor && (pActor->GetLinkedVehicle() || MountedGunOf(pActor)) && !box.IsEmpty())
			return HeadPoint(pEntity);
		return c;
	}

	// what one walks through: leaves, grass, tree tops, twigs, water; and
	// what one also sees (and shoots) through: wire mesh fences, barbed
	// wire, grates, glass. Everything else is in the way: planks, sheet
	// metal, walls, rocks (the bullets go through some; eyes and feet do not)
	// What a round flies through (eT_Shoot) is what the bullet itself does:
	// a surface whose pierceability is over the round's 7 (CBullet stops at 7
	// or less). The warehouses' railings are a ray proxy of
	// mat_metal_RayProxy, 11: to its eyes and its cover a wall, to the rounds
	// nothing. Behind one it sat "hidden" 11 s, shot 25 times through it, its
	// own shots held "something in the way" 83 frames - the user's game of
	// 2026-10-26. eT_Fire: an eye's or a round's line goes through
	enum EThrough { eT_Walk = 1, eT_See = 2, eT_Shoot = 4 };
	const int eT_Fire = eT_See | eT_Shoot;
	const int SHOT_PIERCE = 7;    // a round's pierceability (Bullet.xml)
	int Through(int surfaceIdx)
	{
		static signed char s_known[1024];
		static bool s_init = false;
		if (!s_init)
		{
			memset(s_known, -1, sizeof(s_known));
			s_init = true;
		}
		if (surfaceIdx >= 0 && surfaceIdx < 1024 && s_known[surfaceIdx] >= 0)
			return s_known[surfaceIdx];
		IMaterialManager* pMaterials = gEnv->p3DEngine ? gEnv->p3DEngine->GetMaterialManager() : 0;
		ISurfaceTypeManager* pTypes = pMaterials ? pMaterials->GetSurfaceTypeManager() : 0;
		ISurfaceType* pType = pTypes ? pTypes->GetSurfaceType(surfaceIdx) : 0;
		const char* name = pType ? pType->GetName() : "";
		int through = 0;
		if (strstr(name, "leaves") || strstr(name, "grass") || strstr(name, "vegetation") || strstr(name, "canopy")
			|| strstr(name, "twigs") || strstr(name, "bushes") || strstr(name, "water") || strstr(name, "raindrop"))
			through = eT_Walk | eT_See;
		else if (strstr(name, "chainlink") || strstr(name, "barbwire") || strstr(name, "grate")
			|| (strstr(name, "glass") && !strstr(name, "bulletproof"))
			// (railings' ray proxies, pierceable bars, ladders, invisible walls)
			|| strstr(name, "RayProxy") || strstr(name, "pierceable") || strstr(name, "ladder") || strstr(name, "nodraw"))
			through = eT_See;
		// (and glass that breaks: thick glass is 7, the first round breaks it)
		if ((pType && pType->GetPhyscalParams().pierceability > SHOT_PIERCE)
			|| (strstr(name, "glass") && !strstr(name, "bulletproof") && !strstr(name, "unbreakable")))
			through |= eT_Shoot;
		if (surfaceIdx >= 0 && surfaceIdx < 1024)
			s_known[surfaceIdx] = (signed char)through;
		return through;
	}

	// a surface's name (the traces)
	const char* SurfaceName(int surfaceIdx)
	{
		IMaterialManager* pMaterials = gEnv->p3DEngine ? gEnv->p3DEngine->GetMaterialManager() : 0;
		ISurfaceTypeManager* pTypes = pMaterials ? pMaterials->GetSurfaceTypeManager() : 0;
		ISurfaceType* pType = pTypes ? pTypes->GetSurfaceType(surfaceIdx) : 0;
		return pType ? pType->GetName() : "?";
	}

	// what it holds in the left hand (no wall to its eyes: the review)
	IPhysicalEntity* s_heldPhys = 0;

	// hits in its cover by one its rays say does not see it there (OnDamaged):
	// what hides it stops nothing of his (Survive leaves it)
	int s_shotThrough = 0;
	float s_shotThroughAt = -100.0f;

	// covers it gave up (no cover from their rounds, no way there): not
	// offered again for a minute (AskCover names them, the host's FindCover
	// leaves them out). At the gate it was given the middle of the LTV it
	// had just left, again and again (the user's game of 2026-10-26)
	struct SBadCover { Vec3 at; float when; bool shot; };
	std::vector<SBadCover> s_badCovers;

	// when it last stood by the leader's vehicle waiting to be seated (armor,
	// no climbing onto the car: SuitStep, Think)
	float s_boardingAt = -100.0f;

	// a LAW shot or a C4 charge under way (HeavyStep): the LAW, the C4 or the
	// detonator stays in its hands meanwhile (ChooseWeapon, Loot leave it),
	// armor on (SuitStep)
	struct SHeavy
	{
		int phase;              // 0 none; the LAW: 1 going for a shot, 2 taking it out, 3 aiming, 4 guiding the rocket, 5 what it did;
		                        // C4: 11 to the vehicle, 12 taking it out, 13 planting, 14 away from it, 15 the detonator, 16 what it did
		float phaseAt, nextAt, scanAt, steadySince, checkAt, clearAt, waitSince, selectAt, pressedAt, flight, firedAt;
		int steppedFrame;       // the think it was last stepped in (Think: one it was not, the job is over)
		bool told;              // the job was ordered (the order itself is done with once it began)
		int jobKind;            // the order's kind for the job: 0 either, 1 the LAW only, 2 C4 only
		int placeTries;         // places it went to for a shot this job (ShotPlace)
		EntityId target;
		int aimIndex;           // which of VehicleAims the rocket goes to
		Vec3 aim, impact;       // where it aims, where the rocket would hit
		Vec3 spot;              // C4: the side of the vehicle it plants on; then where it goes away to
		int fired, misses, tries, planted;
		EntityId plantedOn;     // a charge of its on that vehicle, since (set off later if it had to do something else)
		float plantedAt;
		EntityId fetch;         // the LAW or C4 it went to pick up for a target
		string objective;       // the objective the job is for ("" none)
		bool ordered;           // told to (the AI agent): kind 0 either, 1 the LAW, 2 C4, 3 set off its charge; "" the best target
		int orderKind;
		string orderTarget;
		float orderAt;
		SHeavy(): phase(0), phaseAt(0), nextAt(0), scanAt(0), steadySince(-1), checkAt(0), clearAt(0), waitSince(-1), selectAt(0),
			pressedAt(-1), flight(0), firedAt(-100), steppedFrame(0), told(false), jobKind(0), placeTries(0), target(0), aimIndex(0), aim(ZERO), impact(ZERO), spot(ZERO), fired(0), misses(0), tries(0),
			planted(0), plantedOn(0), plantedAt(-100), fetch(0), ordered(false), orderKind(0), orderAt(0) {}
	} s_heavy;
	std::map<EntityId, float> s_heavyNoLine;    // vehicles it found no shot at nor way to: left alone till then
	EntityId s_chase = 0;                       // the enemy an objective wants dead it goes after (Think)
	float s_fetchPauseUntil = 0.0f;             // no LAW or C4 fetched till then (one was left for a fight)
	struct SBadPlace { EntityId target; Vec3 at; float when; };
	std::vector<SBadPlace> s_badPlaces;         // places it walked to and had no shot at that vehicle from (a minute)
	std::set<EntityId> s_playerVehicles;        // vehicles a player sat in (ScanObjectives): no objective's target

	// vehicles the host's game says are destroyed (OnPath op 3): a client
	// learns of a vehicle's destruction late or not at all - the AA gun it
	// destroyed stayed "0% damaged" in its game, the objective done on the
	// host's. (Not from a vehicle's explosion here: a tank's fuel tank blows
	// up with the tank's id and the tank stands)
	std::map<EntityId, float> s_blownUp;
	bool Wrecked(IVehicle* pVehicle)
	{
		return pVehicle->IsDestroyed() || s_blownUp.find(pVehicle->GetEntityId()) != s_blownUp.end();
	}

	// vehicles' damage as the host's game has it (OnPath op 5): a client never
	// learns of it - the companion's game had the jeep it hid by at 0.00 while
	// the host's had it at 0.03-0.99; its checks for a vehicle shot to pieces
	// next to it (no cover there, no shot past it, no revive by it while
	// they shoot) never fired. Its own game's figure for one the host never
	// told of (the host's own game: its own)
	std::map<EntityId, float> s_hostDamage;

	// how near a vehicle is to blowing up: its hull's damage (it blows at 1),
	// else its major parts'. The whole's figure stays low - wheels and lights
	// count in it: an LTV blew up at 0.44 with its hull at 1.00 (a test of
	// 2026-10-26)
	float Wear(IVehicle* pVehicle)
	{
		for (int i = 0; i < pVehicle->GetComponentCount(); ++i)
			if (IVehicleComponent* pPart = pVehicle->GetComponent(i))
				if (!stricmp(pPart->GetComponentName(), "hull"))
					return pPart->GetDamageRatio();
		return pVehicle->GetDamageRatio(true);
	}

	// an entity the host's game names by its id there: the same id here for
	// the level's own entities, by the name else (one spawned while playing,
	// one a load put under another id)
	EntityId MirrorId(EntityId hostId, const char* name)
	{
		IEntity* pEntity = gEnv->pEntitySystem->GetEntity(hostId);
		if (!pEntity || (name && *name && strcmp(pEntity->GetName(), name)))
			pEntity = name && *name ? gEnv->pEntitySystem->FindEntityByName(name) : 0;
		return pEntity ? pEntity->GetId() : 0;
	}

	// asks the host's game for all the vehicles' damage (its game forgot it:
	// joined, a load)
	void AskVehicleDamage()
	{
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->CoopSendSyncToServer(15, 8, 0, "", "", 0, 0.0f);
	}

	float DamageOf(IVehicle* pVehicle)
	{
		std::map<EntityId, float>::const_iterator it = s_hostDamage.find(pVehicle->GetEntityId());
		return it != s_hostDamage.end() ? it->second : Wear(pVehicle);
	}

	// what the active objectives want destroyed or killed (ScanObjectives)
	struct SObjTarget { EntityId id; string objective; bool vehicle; };
	std::vector<SObjTarget> s_objTargets;

	const SObjTarget* ObjectiveTarget(EntityId id)
	{
		for (size_t i = 0; i < s_objTargets.size(); ++i)
			if (s_objTargets[i].id == id)
				return &s_objTargets[i];
		return 0;
	}

	// what is in this player's left hand now: part of itself for the walking
	// checks (a 100 kg bin in its hands is in front of it)
	IPhysicalEntity* HeldPhysics(CPlayer* pMe)
	{
		COffHand* pOffHand = pMe ? static_cast<COffHand*>(pMe->GetWeaponByClass(CItem::sOffHandClass)) : 0;
		IEntity* pHeld = pOffHand && pOffHand->CoopHeldId() ? gEnv->pEntitySystem->GetEntity(pOffHand->CoopHeldId()) : 0;
		return pHeld ? pHeld->GetPhysics() : 0;
	}

	// the first thing in the way along a ray for the eyes (eT_See) or the
	// feet (eT_Walk); false: nothing
	bool FirstBlock(const Vec3& from, const Vec3& dir, int objects, IPhysicalEntity** pSkip, int nSkip, ray_hit& block, int mode = eT_See)
	{
		ray_hit hits[12];
		for (int i = 0; i < 12; ++i)
		{
			hits[i].dist = -1.0f;
			hits[i].pCollider = 0;
		}
		gEnv->pPhysicalWorld->RayWorldIntersection(from, dir, objects, rwi_pierceability0 | rwi_colltype_any, hits, 12, pSkip, nSkip);
		// (the ground itself is never seen through, whatever grows on it:
		// Harbor's terrain layers are grass, leaves and vegetation - the
		// hill between it and three soldiers 110-145 m off was see-through,
		// it fired the car's gun into the hill for a minute, the user's game
		// of 2026-10-25)
		// (nor by a round: the terrain's layers are 14, over a round's 7)
		// (a body is no surface a round goes through: flesh and feet are 10 -
		// a line of fire through its target was a line at nothing)
		bool found = false;
		for (int i = 0; i < 12; ++i)
		{
			if (hits[i].dist < 0.0f || !hits[i].pCollider || hits[i].pCollider == s_heldPhys)
				continue;
			const bool ground = hits[i].bTerrain != 0 && (mode & (eT_See | eT_Shoot));
			int through = ground ? 0 : Through(hits[i].surface_idx);
			if ((through & eT_Shoot) && (hits[i].pCollider->GetType() == PE_LIVING || hits[i].pCollider->GetType() == PE_ARTICULATED))
				through &= ~eT_Shoot;
			if (through & mode)
				continue;
			if (!found || hits[i].dist < block.dist)
			{
				block = hits[i];
				found = true;
			}
		}
		return found;
	}

	bool ShotPoint(IActor* pFrom, const Vec3& eye, IActor* pTarget, Vec3& out, const Vec3* pMuzzle = 0, int mode = eT_See);

	// a ray's hit is on this entity: its own physics, or another physical
	// entity of it (a soldier's skeleton, what bullets and rays meet, is not
	// his living entity: the line that met the gunner's head was taken for
	// something else, 2026-10-21)
	bool HitIs(const ray_hit& hit, IEntity* pEntity)
	{
		return hit.pCollider && pEntity && (hit.pCollider == pEntity->GetPhysics() || gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) == pEntity);
	}

	// nothing in the way between the eye and the target (mode: what the line
	// goes through; eT_Fire for a round's line too)
	bool Visible(IActor* pFrom, const Vec3& eye, IEntity* pTarget, const Vec3& to, int mode = eT_See)
	{
		IPhysicalEntity* skip[2];
		int n = 0;
		if (IPhysicalEntity* p = pFrom->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (IVehicle* pVehicle = pFrom->GetLinkedVehicle())
			if (IPhysicalEntity* p = pVehicle->GetEntity()->GetPhysics())
				skip[n++] = p;
		// leaves and grass do not hide anyone; a wall, a fence, a plank does
		ray_hit hit;
		const Vec3 dir = to - eye;
		if (!FirstBlock(eye, dir, ent_all, skip, n, hit, mode))
			return true;
		IPhysicalEntity* pTargetPhys = pTarget->GetPhysics();
		if (HitIs(hit, pTarget))
			return true;
		// the target's vehicle counts as the target (a gunner behind his gun),
		// so does the mounted gun he stands behind (the ray to his chest ends
		// in its body; AimPoint sends the shots at his head)
		if (IActor* pActor = ActorOf(pTarget->GetId()))
		{
			if (IVehicle* pVehicle = pActor->GetLinkedVehicle())
				if (hit.pCollider && hit.pCollider == pVehicle->GetEntity()->GetPhysics())
					return true;
			// (only when a line reaches some part of him: one wholly behind
			// the gun was picked and never shot at, its fire held for good)
			if (IEntity* pGun = MountedGunOf(pActor))
				if (hit.pCollider && hit.pCollider == pGun->GetPhysics())
				{
					Vec3 reach;
					return ShotPoint(pFrom, eye, pActor, reach, 0, mode);
				}
		}
		return hit.dist > dir.GetLength() - 0.5f;
	}

	// a point of him a ray from the eye reaches first (him, not his gun's
	// shield or body): his head, neck, shoulders, chest, in that order. A
	// gunner behind a mounted gun: the ray to his head met the gun's body,
	// no shot came, he shot it down (the user's game of 2026-10-18)
	bool ShotPoint(IActor* pFrom, const Vec3& eye, IActor* pTarget, Vec3& out, const Vec3* pMuzzle, int mode)
	{
		IEntity* pEntity = pTarget->GetEntity();
		IPhysicalEntity* pTargetPhys = pEntity->GetPhysics();
		ICharacterInstance* pChar = pEntity->GetCharacter(0);
		ISkeletonPose* pPose = pChar ? pChar->GetISkeletonPose() : 0;
		if (!pPose || !pTargetPhys)
			return false;
		IPhysicalEntity* skip[2];
		int n = 0;
		if (IPhysicalEntity* p = pFrom->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (IVehicle* pVehicle = pFrom->GetLinkedVehicle())
			if (IPhysicalEntity* p = pVehicle->GetEntity()->GetPhysics())
				skip[n++] = p;
		static const char* const bones[] = { "Bip01 Head", "Bip01 Neck", "Bip01 R Clavicle", "Bip01 L Clavicle", "Bip01 Spine3", "Bip01 R UpperArm", "Bip01 L UpperArm", "Bip01 Spine2" };
		const Matrix34& slot = pEntity->GetSlotWorldTM(0);
		for (int i = 0; i < sizeof(bones) / sizeof(bones[0]); ++i)
		{
			const int16 id = pPose->GetJointIDByName(bones[i]);
			if (id < 0)
				continue;
			const Vec3 at = slot * pPose->GetAbsJointByID(id).t;
			ray_hit hit;
			if (!FirstBlock(eye, (at - eye) * 1.05f, ent_all, skip, n, hit, mode) || !HitIs(hit, pEntity))
				continue;
			// (and from where the bullet leaves: the gun a little lower than
			// the eyes saw his head over the mounted gun's body, its line ran
			// into the body)
			if (pMuzzle && (!FirstBlock(*pMuzzle, (at - *pMuzzle) * 1.05f, ent_all, skip, n, hit, eT_Shoot) || !HitIs(hit, pEntity)))
				continue;
			out = at;
			return true;
		}
		return false;
	}

	// ------------------------------------------------------------------
	// JSON
	string Esc(const char* text)
	{
		string out = "\"";
		for (const unsigned char* p = (const unsigned char*)(text ? text : ""); *p; ++p)
		{
			switch (*p)
			{
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (*p < 0x20)
				{
					char buf[8];
					sprintf(buf, "\\u%04x", *p);
					out += buf;
				}
				else
					out += (char)*p;
			}
		}
		return out + "\"";
	}

	string Num(float f)
	{
		string s;
		s.Format("%.1f", f);
		return s;
	}

	string Vec(const Vec3& v)
	{
		string s;
		s.Format("[%.1f,%.1f,%.1f]", v.x, v.y, v.z);
		return s;
	}

	const char* Compass(const Vec3& d)
	{
		static const char* names[] = { "north", "north-west", "west", "south-west", "south", "south-east", "east", "north-east" };
		float a = Yaw(d);  // 0 north (+y), counter-clockwise
		int i = (int)floorf((Wrap(a) + gf_PI2 + gf_PI / 8.0f) / (gf_PI / 4.0f)) % 8;
		return names[i];
	}

	// ------------------------------------------------------------------
	// what happened: events and chat, read by the agent (observe)
	struct SLine { int n; float t; string from, text; };
	std::deque<SLine> s_events, s_chat;
	int s_eventN = 0, s_chatN = 0;
	int s_eventsRead = 0, s_chatRead = 0;

	void Event(const char* fmt, ...)
	{
		char buf[512];
		va_list args;
		va_start(args, fmt);
		vsnprintf(buf, sizeof(buf), fmt, args);
		va_end(args);
		buf[sizeof(buf) - 1] = 0;
		SLine l = { ++s_eventN, Now(), "", buf };
		s_events.push_back(l);
		while (s_events.size() > 60)
			s_events.pop_front();
		CryLogAlways("[CoopAgent] %s", buf);
	}

	// ------------------------------------------------------------------
	// the bot
	enum EOrder { eO_Free, eO_Follow, eO_Hold, eO_Goto, eO_Attack, eO_Revive };
	const char* const s_orderNames[] = { "free", "follow", "hold", "goto", "attack", "revive" };

	struct SBrain
	{
		EOrder order;
		string leader;          // follow: whom ("" = the host)
		string target;          // attack / revive: whom ("" = choose)
		Vec3 spot;              // goto / hold
		bool haveSpot;
		bool fireAtWill;
		string doing;           // what it does now, in words
		// fighting
		EntityId enemy;
		float burstUntil, pauseUntil, reloadAt, switchAt;
		bool attackHeld;
		// moving: how it gets on toward where it goes (the least way left,
		// since when), how often it got nowhere there, a few steps along
		// what is in the way
		Vec3 progGoal;
		float progBest, progAt, progSeen, progPath;
		int stuck;
		Vec3 slideDir;
		float slideUntil;
		bool slidePressed;                 // a step aside from a place it presses on at: over any plan
		Vec3 stageAt;                      // where it stood at the last look at what is in the way
		int pressTries;                    // jumps and steps aside from where it presses on
		float pressLeft;                   // the way left at the last of them: back to there is no gain
		std::vector<Vec3> local;           // a way round close by, found on its own
		Vec3 localFor;                     // to where
		float localAt;
		int localStage, localPlans;
		Vec3 nextCheckFor, toCheckFor;     // straight there, looked at when
		float nextCheckAt, toCheckAt;
		bool nextClear, toClear;
		float wayCheckAt, wayCheckPath;    // the way's farthest point in reach, looked for when
		float farSince, askAt;
		float reportAt;                    // where it is in its own game, told to the host's then
		// reviving
		bool useHeld;
		EntityId useFor;
		float useSince;
		// what was seen before (events)
		std::map<EntityId, bool> downSeen;
		float lastHealth;
		bool wasDown;
		bool named;
		// weapons: when it looks again, the one it goes to pick up
		float weaponAt;
		EntityId loot;
		string lootClass;        // what it is (gone from the ground once taken)
		float lootSince, useAt, useBlocked;
		int lootUses;            // use pressed at the one it goes for
		float lootNear;          // the closest its eyes came to it
		std::map<EntityId, float> lootFailed;   // given up on, and when (tried again a minute later)
		std::map<EntityId, float> lootSeen;     // lying with no owner since then (LootSettled)
		// a way around what is in the way (from the host's game: its AI
		// navigation), and where to
		std::vector<Vec3> path;
		Vec3 pathGoal;
		float pathAt, pathAskAt;
		float pathNoneAt;       // the host's game found no way there, then, to
		Vec3 pathNoneGoal;
		bool localFound;        // the way round close by gets there (not just nearer)
		bool doorMode;          // along the host's way point by point (its own squares find none)
		Vec3 doorFor;
		float arriveBlockedSince;   // next to the one it follows with something between, since
		float unreachSince, unreachBest, unreachCheckAt;   // the one it follows out of a straight walk since, the nearest it came, next look
		float jumpAt;           // when it last jumped up onto something on its way
		// a climb up onto something (ClimbStep): till then (0: none), toward,
		// from that height, so high, the jumps so far, its phase and since when
		float climbUntil, climbSince, climbFromZ, climbRise, climbPhaseAt, climbSeenAt, climbLookAt, climbGroundAt;
		Vec3 climbDir, climbStart;
		int climbJumps, climbPhase;
		bool climbStrength, climbWasAir, climbPressed;
		int climbMode;          // 0 a bank, a ledge (a run at it); 1 up to the leader on what he stands on (straight up, on over the edge at the top)
		bool climbOver;         // over a fence, a closed gate: down on the far side is the point, not up
		float climbOverDist;    // along climbDir from the start: past it
		float noWayAt;          // its own squares last found no way then
		float fenceLookAt;      // next look for a fence to jump over
		Vec3 climbPlace;        // where climbs failed lately, and how often
		float climbPlaceAt;
		int climbFails;
		float waitWayUntil;     // stands till then for the host's way (its own squares only got nearer)
		float reviveSince;      // at the body of whom it revives, since
		float reachFailSince;   // next to the body with something between, since
		EntityId bodyToldFor;   // said where the host's game has his body
		// staying alive in a fight: a side step, a crouch; falling back hurt
		float dodgeUntil, dodgeSide;
		bool retreating;
		float hitAt;            // when it was last hit
		EntityId lastFought;    // the last one it said it fights (no repeats)
		int bursts, heldFire, stuckTimes, unseen, turning;   // for the log, now and then
		float dropAt;           // a thing it holds in the left hand goes, then
		EntityId downedFor;     // the downed teammate it goes to, since when
		float downedSince;
		float statsAt;
		float enemySeenAt;      // when its enemy was last in sight
		// falling back: to cover the host's game found (out of the enemy's
		// sight), since when, and when it may fall back again
		Vec3 cover;
		bool haveCover;
		float coverAskAt, retreatSince, recoveredAt;
		float spreadHeldAt;     // FightStep held a burst back for the spread then
		float smallFarAt;       // FightStep aimed at a small target far off then (a gunner behind his gun's shield)
		float coverAt;          // when the host's game named that cover
		float peekUntil;        // fighting from cover: up shooting / down
		bool peekUp;
		int coverPeek;          // how it fights from the cover: 0 standing up, 1 leaning left, 2 right, 3 no shot
		float peekSince;        // up (or down) since
		float peekSeenAt;       // its enemy last in sight while up
		int peekSide;           // the side it leans out to now (it changes sides)
		float openSince;        // fighting in the open since (-1: not)
		int peeks, peekHits, hiddenReloads;   // for the log, now and then
		int leanPeeks;          // of the peeks, leaning out round the cover's side
		int hitsConfirmed;      // its hits the server marked (the last minute)
		float leanHoldUntil;    // the agent's "lean": held till then, to that side
		int leanHoldSide;
		float zoomAt;           // the sights may go up or down again then
		bool zoomWant;          // FightStep wants the sights up this frame
		bool cloakEscape;       // falling back cloaked (out of their sight)
		float strengthJumpAt;   // a strength jump onto what is in the way: wanted since (-1: none)
		Vec3 strengthJumpDir;
		float heavyHitAt;       // hit by a heavy gun (a vehicle's, a minigun, a rocket) then
		float retreatNowAt;     // shot in cover by a heavy gun then: falls back (Survive, within 1 s)
		Vec3 ownNoneFor;        // its own squares found no way to there, then
		float ownNoneAt;
		Vec3 longWayFor;        // the host's long way round taken for there, then
		float longWayAt;
		Vec3 circleAt;          // where it has been going round in a few metres since, to the one it follows
		float circleSince, circleLast, circleBest;
		Vec3 sjPlace;           // where it tried strength jumps lately, and how often
		float sjPlaceAt;
		int sjTries;
		float meleeAt;          // a blow at one right next to it again then
		float meleeWantUntil;   // strength wanted for a blow till then
		int suitSwitches;
		float suitHoldUntil;    // the agent's own suit mode kept till then (0: SuitStep chooses)
		bool coverOpenAsk;      // the cover was asked for in the open, not shot at (one with no shot is no use then)
		Vec3 pathAskGoal;       // the last way asked for, to where
		Vec3 waitedFor;         // it stood for the host's way to there, then
		float waitedAt;
		float fineGridAt;       // the quarter-metre squares looked at last then
		float fightOpen, fightHidden, fightPeek, fightBack;   // seconds this minute
		// (the user's game of 2026-10-21: it ran 12-28 m off under fire with a
		// cover 4-11 m away, never cloaked, went back to a cover from before a
		// load) where a fall back started, how its cover hides it, since when
		// it is there, when its fight state was last renewed, lying down till
		// when, where it goes cloaked, when a teammate was seen go down
		Vec3 retreatFrom;
		bool coverProne;        // the cover hides it lying down only
		float coverReachedAt;   // in the cover since (-1: not there)
		float freshAt;          // its fight state renewed then (down, up, put elsewhere)
		float proneUntil;       // lying down till then
		float popUpUntil;       // up in its cover shooting back at one who hits it there, till then
		float upUntil;          // no cover: up shooting back (crouched or standing) till then
		bool upCrouched;
		Vec3 cloakGoal;         // moving cloaked to there (zero: the cover not known yet)
		float cloakSince;       // cloakEscape set then
		float cloakSeconds, proneSeconds;   // this minute (for the log)
		int cloaks;             // cloaked moves begun this minute
		bool cloakForRevive;    // the cloaked move goes to a downed teammate
		float coverBest, coverBestAt;   // the nearest it came to its cover, when
		float coverTrackAt;     // the way to its cover looked at last then (a while not: the count starts again)
		float moveLeft;         // MoveTo's way left (its own squares' way round and on), to where, when
		Vec3 moveLeftFor;
		float moveLeftAt;
		float uncloakAt;        // out of the cloak then (no shot for a moment: the server may still have it cloaked)
		float tetherRadiusFor;  // the tether round the downed teammate it goes to (set once for him)
		float cloakBest, cloakBestAt;   // the nearest it came to the cloaked move's goal, when
		std::map<EntityId, float> downAt;   // a teammate seen go down then
		SBrain(): order(eO_Free), spot(ZERO), haveSpot(false), fireAtWill(true), enemy(0), burstUntil(0), pauseUntil(0), reloadAt(0),
			switchAt(0), attackHeld(false), progGoal(ZERO), progBest(1e9f), progAt(0), progSeen(-100), progPath(-100), stuck(0),
			slideDir(ZERO), slideUntil(0), slidePressed(false), stageAt(ZERO), pressTries(0), pressLeft(1e9f), localFor(ZERO), localAt(-100), localStage(0), localPlans(0), nextCheckFor(ZERO), toCheckFor(ZERO),
			nextCheckAt(0), toCheckAt(0), nextClear(true), toClear(true), wayCheckAt(0), wayCheckPath(-100), farSince(-1), askAt(0), reportAt(0), useHeld(false), useFor(0), useSince(0), lastHealth(-1), wasDown(false), named(false),
			weaponAt(0), loot(0), lootSince(0), useAt(0), useBlocked(0), pathGoal(ZERO), pathAt(-100), pathAskAt(0), pathNoneAt(-100), pathNoneGoal(ZERO),
			localFound(false), doorMode(false), doorFor(ZERO), fenceLookAt(0), arriveBlockedSince(-1), unreachSince(-1), unreachBest(0), unreachCheckAt(0), jumpAt(-100), climbUntil(0), climbSince(0), climbFromZ(0), climbRise(0), climbPhaseAt(0), climbSeenAt(0), climbLookAt(0), climbGroundAt(-1), climbDir(ZERO), climbStart(ZERO), climbJumps(0),
			climbPhase(0), climbStrength(false), climbWasAir(false), climbPressed(false), climbMode(0), climbOver(false), climbOverDist(0), noWayAt(-100), climbPlace(ZERO), climbPlaceAt(-100), climbFails(0), waitWayUntil(0), reviveSince(-1), reachFailSince(-1), bodyToldFor(0),
			dodgeUntil(0), dodgeSide(1), retreating(false), hitAt(-100), lastFought(0), bursts(0), heldFire(0), stuckTimes(0), unseen(0), turning(0), statsAt(0), dropAt(0), downedFor(0), downedSince(0), enemySeenAt(-100),
			cover(ZERO), haveCover(false), coverAskAt(0), retreatSince(-100), recoveredAt(-100), spreadHeldAt(-100), smallFarAt(-100),
			coverAt(-100), peekUntil(0), peekUp(true), coverPeek(0), peekSince(0), peekSeenAt(-100), peekSide(1), openSince(-1), peeks(0), leanPeeks(0), hitsConfirmed(0), leanHoldUntil(0), leanHoldSide(0),
			peekHits(0), hiddenReloads(0), zoomAt(0), zoomWant(false), cloakEscape(false), strengthJumpAt(-1), strengthJumpDir(ZERO), sjPlace(ZERO), sjPlaceAt(-100), sjTries(0), heavyHitAt(-100), retreatNowAt(-100), ownNoneFor(ZERO), ownNoneAt(-100), longWayFor(ZERO), longWayAt(-100), circleAt(ZERO), circleSince(-1), circleLast(-100), circleBest(0), meleeAt(0), meleeWantUntil(0),
			suitSwitches(0), suitHoldUntil(0), coverOpenAsk(false), pathAskGoal(ZERO), waitedFor(ZERO), waitedAt(-100), fineGridAt(-100), fightOpen(0), fightHidden(0), fightPeek(0), fightBack(0),
			retreatFrom(ZERO), coverProne(false), coverReachedAt(-1), freshAt(-100), proneUntil(0), popUpUntil(-100), upUntil(-100), upCrouched(true), cloakGoal(ZERO), cloakSince(-100),
			cloakSeconds(0), proneSeconds(0), cloaks(0), cloakForRevive(false), coverBest(1e9f), coverBestAt(-100), coverTrackAt(-100), moveLeft(0), moveLeftFor(ZERO), moveLeftAt(-100), uncloakAt(-100), tetherRadiusFor(12), cloakBest(1e9f), cloakBestAt(-100) {}
	} s_bot;

	// where the downed teammates lie in the host's game, and when it said so
	struct SHostBody
	{
		Vec3 pos;
		float at;
	};
	std::map<string, SHostBody> s_hostBodies;

	// who shot it, lately: when first and last, how often, from where (the
	// server's damage indicator; a hit its suit's armor took left its health
	// as it was, and only a third to two thirds of the hits were noticed)
	struct SThreat
	{
		float first, last;
		float gunAt;            // the last round of a gun of his
		int hits;
		Vec3 pos;
		SThreat(): first(0), last(-100), gunAt(-100), hits(0), pos(ZERO) {}
	};
	std::map<EntityId, SThreat> s_threats;
	std::vector<float> s_hitTimes;          // when it was hit lately

	int HitsWithin(float seconds)
	{
		int n = 0;
		for (size_t i = 0; i < s_hitTimes.size(); ++i)
			if (Now() - s_hitTimes[i] < seconds)
				++n;
		return n;
	}

	// what it was doing in a fight is over: it went down or got up, or it is
	// somewhere else at once (a checkpoint load, the host's game moved it).
	// The cover, the way, the fall back and who shot it were of another place
	// and moment: after a load it walked 35 m back to the cover it had died
	// by, the fall back went on after its death (the user's game of
	// 2026-10-21)
	void ResetFight(const char* why)
	{
		const bool had = s_bot.retreating || s_bot.haveCover || !s_threats.empty() || s_bot.cloakEscape;
		s_bot.retreating = false;
		s_bot.retreatNowAt = -100.0f;
		s_bot.cloakEscape = false;
		s_bot.haveCover = false;
		s_bot.coverAskAt = 0.0f;
		s_bot.coverReachedAt = -1.0f;
		s_bot.coverProne = false;
		s_bot.path.clear();
		s_bot.pathAt = -100.0f;
		s_bot.loot = 0;
		s_bot.openSince = -1.0f;
		s_bot.peekUp = false;
		s_bot.heavyHitAt = -100.0f;
		s_bot.recoveredAt = -100.0f;
		s_bot.hitAt = -100.0f;
		s_bot.proneUntil = 0.0f;
		s_bot.popUpUntil = -100.0f;
		s_bot.upUntil = -100.0f;
		s_bot.enemy = 0;
		s_bot.cloakForRevive = false;
		s_bot.freshAt = Now();
		// (a LAW shot or a C4 charge under way too; a charge planted stays
		// remembered, set off when it is far enough)
		if (s_heavy.phase)
		{
			if ((s_heavy.phase == 12 || s_heavy.phase == 13) && s_heavy.pressedAt >= 0.0f)
			{
				s_heavy.plantedOn = s_heavy.target;
				s_heavy.plantedAt = Now();
			}
			s_heavyNoLine[s_heavy.target] = Now() + 30.0f;
			s_heavy.phase = 0;
			s_heavy.nextAt = Now() + 3.0f;
			s_heavy.told = false;
		}
		s_threats.clear();
		s_hitTimes.clear();
		s_shotThrough = 0;
		s_badCovers.clear();
		if (had)
			CryLogAlways("[CoopAgent] the fight so far is over (%s): no cover, fall back or shooters kept", why);
	}

	// the one who shot it last within that long (0: nobody)
	EntityId LastShooter(float within)
	{
		EntityId best = 0;
		float at = Now() - within;
		for (std::map<EntityId, SThreat>::const_iterator it = s_threats.begin(); it != s_threats.end(); ++it)
			if (it->second.last >= at)
			{
				at = it->second.last;
				best = it->first;
			}
		return best;
	}

	// testing: COOP_TEST_OLD_MOVE=1 in the environment - the companion's ways,
	// its run and its view as before 2026-11-02 (the host's navigation up any
	// slope, no walk along the leader's trail, sideways on its walks)
	bool OldMove()
	{
		static const bool s_old = getenv("COOP_TEST_OLD_MOVE") != 0;
		return s_old;
	}

	// what SteerInput hands the player input
	struct SControl
	{
		Vec3 moveDir;           // world, horizontal (zero: stand)
		bool look;              // turn to yaw/pitch
		bool lookAim;           // the look is FightStep's aim at its enemy
		float yaw, pitch;
		float turnRate;         // radians a second
		bool sprint;
		bool jump;
		bool crouch;
		int lean;               // -1 left, 1 right (out round a corner of its cover)
		bool prone;             // lying down (crouch wins over it)
		int ladder;             // on a ladder: 1 up, -1 down, 0 holds still
		SControl(): moveDir(ZERO), look(false), lookAim(false), yaw(0), pitch(0), turnRate(6.0f), sprint(false), jump(false), crouch(false), lean(0), prone(false), ladder(0) {}
	} s_ctl;

	// its walk: its view, its run, the leader's trail
	struct SWalk
	{
		float aimSeenAt;            // FightStep's enemy last seen in its sights' line
		bool running;               // the sprint key held (on at 12 m of way left, off under 6)
		Vec3 anchor, anchorFor;     // within 4 m of anchor since anchorSince, going to anchorFor
		float anchorSince, anchorSeen;
		std::vector<Vec3> trail;    // where the leader walked (its own game's copy of him), a point a metre
		EntityId trailOf;
		Vec3 trailGoal;             // a way along the trail taken for that goal, till trailUntil
		float trailUntil;
		float trailPathAt;          // the way it is (s_bot.pathAt): another way since ends it
		Vec3 trailFailFor;          // pinned on the trail to there: not again for a minute
		float trailFailAt;
		Vec3 bestFor;               // the least straight distance to bestFor so far, since bestAt
		float best, bestAt;
		int frame;                  // Think's
		int moveFrame;              // MoveTo walked it this think
		float moveBeyond;           // its way left past where it stops
		int facedFrame;             // FaceStep turned it to its way this think
		bool snapOk;                // no door, no corner of its own way close by: running straight ahead is fine
		Vec3 runFor;
		string reviveFor;           // the downed teammate it walks to: the least distance so far, since when
		float reviveBest, reviveBestAt, reviveSeen;
		SWalk(): aimSeenAt(-100.0f), running(false), anchor(ZERO), anchorFor(ZERO), anchorSince(0.0f), anchorSeen(-100.0f), trailOf(0), trailGoal(ZERO), trailUntil(-100.0f),
			trailPathAt(-200.0f), trailFailFor(ZERO), trailFailAt(-100.0f), bestFor(ZERO), best(1e9f), bestAt(0.0f), frame(0), moveFrame(-1), moveBeyond(0.0f), facedFrame(-1),
			snapOk(false), runFor(ZERO), reviveBest(1e9f), reviveBestAt(0.0f), reviveSeen(-100.0f) {}
	} s_walk;

	// on its way along the leader's trail to there
	bool OnTrail(const Vec3& to)
	{
		return !OldMove() && Now() < s_walk.trailUntil && Dist2D(s_walk.trailGoal, to) < 6.0f && s_bot.pathAt == s_walk.trailPathAt && !s_bot.path.empty();
	}

	void Press(CPlayer* pPlayer, const ActionId& action, bool press)
	{
		if (IPlayerInput* pInput = pPlayer->GetPlayerInput())
			pInput->OnAction(action, press ? eAAM_OnPress : eAAM_OnRelease, press ? 1.0f : 0.0f);
	}

	// the fire key: the steps of a think each have their say (FightStep
	// shoots, the cover's step ducks, the suit's step lets go for the cloak),
	// s_bot.attackHeld is the last word so far; the weapon gets the frame's
	// last word once, after the think (ApplyFire). Let go and pressed again
	// in one frame the weapon fired nothing: lying in its cover the fall-back
	// step let go (no enemy within 30 m) and FightStep pressed again, each
	// frame, 23 bursts aimed at a mounted gun's gunner, no round left the gun
	// (the autotester's companion-mg-nest, 2026-10-24)
	bool s_firePressed = false;    // the key down for the weapon, since the last frame
	bool s_burstPending = false;   // FightStep began a burst this frame (counted once the key goes down)
	string s_burstTrace;           // its trace line (coop_test_shottrace)

	void Fire(CPlayer* pPlayer, bool on)
	{
		// not with something in both hands, nor while picking up: the fire
		// key would throw it (one in the left hand leaves the rifle free, as
		// in single player)
		if (on)
			if (COffHand* pOffHand = static_cast<COffHand*>(pPlayer->GetWeaponByClass(CItem::sOffHandClass)))
			{
				const int state = pOffHand->GetOffHandState();
				if ((state & (eOHS_HOLDING_NPC | eOHS_PICKING | eOHS_PICKING_ITEM | eOHS_PICKING_ITEM2 | eOHS_THROWING_OBJECT))
					|| ((state & eOHS_HOLDING_OBJECT) && pOffHand->GetGrabType() != 0))
					on = false;
			}
		s_bot.attackHeld = on;
	}

	void ApplyFire(CPlayer* pPlayer)
	{
		if (pPlayer && s_bot.attackHeld != s_firePressed)
		{
			Press(pPlayer, g_pGame->Actions().attack1, s_bot.attackHeld);
			s_firePressed = s_bot.attackHeld;
			if (s_firePressed && s_burstPending)
			{
				++s_bot.bursts;
				if (!s_burstTrace.empty())
					CryLogAlways("%s", s_burstTrace.c_str());
			}
		}
		s_burstPending = false;
	}

	void HoldUse(CPlayer* pPlayer, bool on, EntityId forWhom)
	{
		// (a thing in the left hand: the use key would throw it - at the body
		// it revives; put down first, the key once the hand is free)
		// (only a thing in the hand: in any other state - a grenade just
		// thrown - the revive takes the key as before)
		if (on && !s_bot.useHeld)
			if (COffHand* pOffHand = static_cast<COffHand*>(pPlayer->GetWeaponByClass(CItem::sOffHandClass)))
				if (pOffHand->CoopHeldId())
				{
					if ((pOffHand->GetOffHandState() & eOHS_HOLDING_OBJECT) && Now() >= s_bot.dropAt)
					{
						Press(pPlayer, g_pGame->Actions().zoom, true);
						Press(pPlayer, g_pGame->Actions().zoom, false);
						s_bot.dropAt = Now() + 1.5f;
						Event("puts down what it holds: its hand for the use key");
					}
					return;
				}
		if (on != s_bot.useHeld)
		{
			Press(pPlayer, g_pGame->Actions().use, on);
			s_bot.useHeld = on;
			s_bot.useSince = Now();
		}
		s_bot.useFor = on ? forWhom : 0;
	}

	void Ask(int op, const char* name)
	{
		if (Now() < s_bot.askAt)
			return;
		s_bot.askAt = Now() + 4.0f;
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->CoopSendSyncToServer(15, op, 0, name ? name : "", "", 0, 0.0f);
	}

	// the weapon in the hands, its clip and what is left
	IWeapon* CurrentWeapon(CPlayer* pPlayer, int* pClip = 0, int* pReserve = 0, string* pName = 0)
	{
		IItem* pItem = pPlayer->GetCurrentItem();
		IWeapon* pWeapon = pItem ? pItem->GetIWeapon() : 0;
		if (pName)
			*pName = pItem ? pItem->GetEntity()->GetClass()->GetName() : "";
		if (pClip) *pClip = -1;
		if (pReserve) *pReserve = -1;
		if (pWeapon)
		{
			IFireMode* pMode = pWeapon->GetFireMode(pWeapon->GetCurrentFireMode());
			if (pMode)
			{
				if (pClip) *pClip = pMode->GetAmmoCount();
				if (pReserve && pMode->GetAmmoType() && pPlayer->GetInventory())
					*pReserve = pPlayer->GetInventory()->GetAmmoCount(pMode->GetAmmoType());
			}
		}
		return pWeapon;
	}

	bool Hostile(IActor* pActor)
	{
		bool hostile = false;
		int alert = 0;
		if (pActor->IsPlayer() || pActor->GetHealth() <= 0 || pActor->GetEntity()->IsHidden())
			return false;
		if (CoopAI::GetMirroredAI(pActor->GetEntityId(), hostile, alert))
			return hostile;
		// (no state here for him: one who shot it with a gun lately is an enemy -
		// the camp's reinforcements of the user's game of 2026-11-03 hit it 121
		// times, it shot none of them)
		if (OldNames())
			return false;
		std::map<EntityId, SThreat>::const_iterator t = s_threats.find(pActor->GetEntityId());
		return t != s_threats.end() && Now() - t->second.gunAt < 30.0f;
	}

	// the enemy to fight: the ordered one, or the nearest one in sight
	// enemies the gun cannot reach for now (seen, but its line of fire runs
	// into a wall, a rock): left alone a while, another one is taken
	std::map<EntityId, float> s_noLineUntil;       // from a vehicle's gun
	std::map<EntityId, float> s_footNoLineUntil;   // on foot (a wall between them for the gun is none on foot)
	EntityId s_footBlockedEnemy = 0;     // on foot: its shots at him blocked, since
	float s_footBlockedSince = -1.0f;
	float s_footBlockedLastAt = -100.0f;

	// its hits on each enemy (the server's hit marker, put on the one it
	// fought then), forgotten 15 s after the last
	struct SMyHits { int n; float last; };
	std::map<EntityId, SMyHits> s_myHits;
	int MyHitsOn(EntityId id, float within)
	{
		std::map<EntityId, SMyHits>::const_iterator it = s_myHits.find(id);
		return it != s_myHits.end() && Now() - it->second.last < within ? it->second.n : 0;
	}

	// in its cover: in sight from where it peeks (standing up, leaning out
	// to either side), one who shot it in the last 20 s
	bool SeenFromPeek(CPlayer* pMe, const Vec3& eye, IActor* pActor, const Vec3& aim)
	{
		if (!s_bot.haveCover || Dist2D(s_bot.cover, pMe->GetEntity()->GetWorldPos()) > 1.5f)
			return false;
		std::map<EntityId, SThreat>::const_iterator threat = s_threats.find(pActor->GetEntityId());
		if (threat == s_threats.end() || Now() - threat->second.last > 20.0f)
			return false;
		// (from where it will be: standing up, from its stance's eye height,
		// not this frame's input, cleared at the top of each think; leaning
		// only the way its cover's peek goes, the way FightFromCover leans)
		const SStanceInfo* pStand = pMe->GetStanceInfo(STANCE_STAND);
		const float standZ = pMe->GetEntity()->GetWorldPos().z + (pStand && pStand->viewOffset.z > 1.0f ? pStand->viewOffset.z : 1.6f);
		const Vec3 upEye(eye.x, eye.y, max(eye.z + 0.15f, standZ));
		const Vec3 right = pMe->GetViewRotation().GetColumn0().GetNormalizedSafe(Vec3(1, 0, 0));
		if (s_bot.coverPeek == 1)
			return Visible(pMe, upEye - right * 0.6f, pActor->GetEntity(), aim);
		if (s_bot.coverPeek == 2)
			return Visible(pMe, upEye + right * 0.6f, pActor->GetEntity(), aim);
		return Visible(pMe, upEye, pActor->GetEntity(), aim);
	}

	EntityId PickEnemy(CPlayer* pMe, const Vec3& eye, float range, float shooterRange = 150.0f)
	{
		if (s_bot.order == eO_Attack && !s_bot.target.empty())
		{
			IActor* pTarget = ActorByName(s_bot.target.c_str());
			if (!pTarget || pTarget->GetHealth() <= 0)
				return 0;
			// (seen: a threat for the suit too)
			if (Visible(pMe, eye, pTarget->GetEntity(), AimPoint(pTarget->GetEntity())))
				s_bot.enemySeenAt = Now();
			return pTarget->GetEntityId();
		}
		// the one it fights stays its target while it is alive and was seen
		// a moment ago (a branch passing between them is no reason to turn
		// to another one and back)
		std::map<EntityId, float>& noLines = pMe->GetLinkedVehicle() ? s_noLineUntil : s_footNoLineUntil;
		std::map<EntityId, float>::iterator noLine = noLines.find(s_bot.enemy);
		const bool currentNoLine = noLine != noLines.end() && Now() < noLine->second;
		if (IActor* pCurrent = s_bot.enemy && !currentNoLine ? ActorOf(s_bot.enemy) : 0)
		{
			const Vec3 aim = AimPoint(pCurrent->GetEntity());
			std::map<EntityId, SThreat>::const_iterator curThreat = s_threats.find(s_bot.enemy);
			const bool curShotMe = curThreat != s_threats.end() && Now() - curThreat->second.last < 10.0f;
			if (Hostile(pCurrent) && aim.GetDistance(eye) < (curShotMe ? max(range, shooterRange) : range))
			{
				if (Visible(pMe, eye, pCurrent->GetEntity(), aim) || SeenFromPeek(pMe, eye, pCurrent, aim))
					s_bot.enemySeenAt = Now();
				const EntityId shooter = LastShooter(1.5f);
				IActor* pShooter = shooter && shooter != s_bot.enemy ? ActorOf(shooter) : 0;
				const bool shooterSeen = pShooter && Hostile(pShooter) && Visible(pMe, eye, pShooter->GetEntity(), AimPoint(pShooter->GetEntity()));
				// (one it has hit twice lately: finished first, in sight, whoever
				// else shoots; it went to each new shooter in turn, the hits spread
				// over all of them, 1 kill in 20 fights. Its hits: the server's hit
				// marker, its health here is only ever 100 or 0)
				const bool wounded = MyHitsOn(s_bot.enemy, 10.0f) >= 2;
				if (Now() - s_bot.enemySeenAt < 2.5f && (!shooterSeen || (wounded && Now() - s_bot.enemySeenAt < 0.5f)))
					return s_bot.enemy;
			}
		}
		EntityId best = 0;
		float bestScore = 1e9f;
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (!Hostile(pActor))
				continue;
			std::map<EntityId, float>::const_iterator skipIt = noLines.find(pActor->GetEntityId());
			if (skipIt != noLines.end() && Now() < skipIt->second)
				continue;
			const Vec3 aim = AimPoint(pActor->GetEntity());
			const float d = aim.GetDistance(eye);
			// the one it fights already a little preferred; one who shot it a
			// moment ago much more (it shot at the nearest while another one
			// shot it down), and up to 150 m (a mounted gun's nest fires from
			// beyond the 80 m it looks on foot)
			std::map<EntityId, SThreat>::const_iterator threat = s_threats.find(pActor->GetEntityId());
			const bool shotMe = threat != s_threats.end() && Now() - threat->second.last < 4.0f;
			// (one an objective wants dead: first, and up to 150 m)
			const bool objective = ObjectiveTarget(pActor->GetEntityId()) != 0;
			if (d > (shotMe || objective ? max(range, shooterRange) : range))
				continue;
			if (!Visible(pMe, eye, pActor->GetEntity(), aim) && !SeenFromPeek(pMe, eye, pActor, aim))
			{
				// testing (coop_test_shottrace 1): why one in reach is not
				// taken, every 3 s per enemy (what the view meets, what he holds)
				static ICVar* pPickTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
				static std::map<EntityId, float> s_pickToldAt;
				if (pPickTrace && pPickTrace->GetIVal() && Now() - s_pickToldAt[pActor->GetEntityId()] > 3.0f)
				{
					s_pickToldAt[pActor->GetEntityId()] = Now();
					IPhysicalEntity* skip[2] = { pMe->GetEntity()->GetPhysics(), 0 };
					int ns = 1;
					if (IVehicle* pOwn = pMe->GetLinkedVehicle())
						if ((skip[1] = pOwn->GetEntity()->GetPhysics()) != 0)
							ns = 2;
					ray_hit hit;
					const bool blocked = FirstBlock(eye, aim - eye, ent_all, skip, ns, hit);
					IEntity* pHit = blocked && hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
					IItem* pHeld = pActor->GetCurrentItem();
					const bool headSeen = Visible(pMe, eye, pActor->GetEntity(), HeadPoint(pActor->GetEntity()));
					CryLogAlways("[CoopAgent] not picked %s (%.0f m): the view to him blocked at %.1f m by %s; he holds %s%s; his head in sight %d",
						pActor->GetEntity()->GetName(), d, blocked ? hit.dist : -1.0f,
						pHit ? pHit->GetName() : blocked ? (hit.pCollider && hit.pCollider->GetType() == PE_STATIC ? "something static" : "terrain") : "nothing",
						pHeld ? pHeld->GetEntity()->GetClass()->GetName() : "nothing", pHeld && static_cast<CItem*>(pHeld)->IsMounted() ? " (mounted)" : "", (int)headSeen);
				}
				continue;
			}
			// (one at a vehicle's gun, behind its shield and the cab, after
			// the others on foot it can hit; one it hit lately first: 4 m nearer
			// as it were a hit, up to 16, the hits on one, not spread over all)
			const float hurt = (float)min(MyHitsOn(pActor->GetEntityId(), 15.0f), 4);
			const float score = d - (pActor->GetEntityId() == s_bot.enemy ? 8.0f : 0.0f) - (shotMe ? 25.0f : 0.0f) + (pActor->GetLinkedVehicle() ? 20.0f : 0.0f) - hurt * 4.0f
				- (objective ? 40.0f : 0.0f);
			if (score < bestScore)
			{
				bestScore = score;
				best = pActor->GetEntityId();
			}
		}
		return best;
	}

	// what the body bumps into on a walk: what a player collides with
	// (walls, fences, rocks, trunks, houses, vehicles, heavy crates); not
	// leaves, grass, bushes (nothing a player collides with), nor the
	// ground (slopes are walked up)
	const int WALK_GEOM = (geom_colltype_player << rwi_colltype_bit) | rwi_stop_at_pierceable;

	// a loose thing too heavy to be pushed aside by walking into it
	bool Heavy(IPhysicalEntity* pPhys)
	{
		if (!pPhys || pPhys->GetType() == PE_STATIC)
			return true;
		pe_status_dynamics dyn;
		return !pPhys->GetStatus(&dyn) || dyn.mass <= 0.0f || dyn.mass > 60.0f;
	}

	// at a downed teammate: about level with him and nothing solid between
	// (a fence, a wall: the use key is not pressed through it)
	bool CanReach(CPlayer* pMe, const Vec3& pos, IActor* pDowned, const Vec3& body)
	{
		// the middle of the body lying there (it lies elsewhere in this
		// game: about where the middle is at that place)
		IEntity* pBody = pDowned->GetEntity();
		AABB box;
		pBody->GetWorldBounds(box);
		Vec3 at = box.IsEmpty() || Dist2D(pBody->GetWorldPos(), body) > 1.0f ? body + Vec3(0, 0, 0.9f) : box.GetCenter();
		if (fabsf(at.z - pos.z) > 1.6f)
			return false;
		IPhysicalEntity* skip[3];
		int n = 0;
		if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (IPhysicalEntity* p = pBody->GetPhysics())
			skip[n++] = p;
		if (IPhysicalEntity* p = HeldPhysics(pMe))
			skip[n++] = p;
		const Vec3 from = pos + Vec3(0, 0, 1.0f);
		const Vec3 dir = at - from;
		ray_hit hit;
		return !gEnv->pPhysicalWorld->RayWorldIntersection(from, dir, ent_static | ent_rigid | ent_sleeping_rigid, WALK_GEOM, &hit, 1, skip, n)
			|| !Heavy(hit.pCollider) || hit.dist > dir.GetLength() - 0.4f;
	}

	IActor* DownedTeammate(CPlayer* pMe, const Vec3& pos, float range)
	{
		IActor* pBest = 0;
		float best = range;
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (pActor == pMe || !IsDown(pActor))
				continue;
			if (s_bot.order == eO_Revive && !s_bot.target.empty() && stricmp(pActor->GetEntity()->GetName(), s_bot.target.c_str()))
				continue;
			const float d = pActor->GetEntity()->GetWorldPos().GetDistance(pos);
			if (d < best)
			{
				best = d;
				pBest = pActor;
			}
		}
		return pBest;
	}

	// a walk straight from one place to another: a ball the width of the
	// body swept at the knees, the waist and the chest through what does
	// not move (a thin ray slipped past the post of a fence the body then
	// was caught on), rays at the middle and both sides against what moves
	// (a bin is pushed aside, a car or a pallet of crates is not)
	// the terrain on the way is no slope too steep to walk up: the balls and
	// rays of a walk do not see it. A river bank of ~50 degrees by the bridge
	// looked a straight walk; the host's way round it was dropped for it, its
	// squares went straight up and it jumped at the bank (the user's game of
	// 2026-10-23). Steep for a metre and a half on end (~40 degrees: 1.25 m
	// up), not a hump: half-metre steps of 40 degrees on the camp's rough
	// ground made its ways under fire "blocked", it went the long way and
	// went down (1 fight of 5 won, 3 of 3 before). Down is walked; where
	// something stands on the slope (stairs, a deck) that is the ground
	const float TERRAIN_RISE = 1.25f;	// up over TERRAIN_RUN metres
	const float TERRAIN_RUN = 1.5f;
	bool TerrainWalkable(const Vec3& from, const Vec3& to)
	{
		I3DEngine* p3D = gEnv->p3DEngine;
		if (!p3D)
			return true;
		// (only up to a place that much higher: on the level - a body lying
		// by the camp's rocks, 2 m off - a hump between is walked round or
		// over; "blocked" there it went to and fro and never revived him)
		if (to.z - from.z < 1.0f)
			return true;
		const float z0 = p3D->GetTerrainElevation(from.x, from.y);
		// (not on the terrain there: a floor, a deck)
		if (fabsf(from.z - z0) > 0.6f)
			return true;
		Vec3 dir = to - from;
		dir.z = 0.0f;
		const float len = dir.GetLength();
		if (len < TERRAIN_RUN)
			return true;
		dir /= len;
		const int back = (int)(TERRAIN_RUN / 0.5f);
		float zs[64];
		const int steps = std::min(63, (int)(len / 0.5f));
		zs[0] = z0;
		for (int k = 1; k <= steps; ++k)
		{
			const Vec3 p = from + dir * (0.5f * (float)k);
			zs[k] = p3D->GetTerrainElevation(p.x, p.y);
			if (k >= back && zs[k] - zs[k - back] > TERRAIN_RISE)
			{
				ray_hit hit;
				if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(p.x, p.y, zs[k] + 2.2f), Vec3(0, 0, -2.1f), ent_static, WALK_GEOM, &hit, 1))
					return false;
			}
		}
		return true;
	}

	bool ClearWay(CPlayer* pMe, const Vec3& from, const Vec3& to, float radius = 0.3f, bool heavyThings = true)
	{
		const Vec3 dir = to - from;
		if (dir.x * dir.x + dir.y * dir.y < 0.04f)
			return true;
		if (!TerrainWalkable(from, to))
			return false;
		// (itself, and what it carries)
		IPhysicalEntity* skip[2];
		int nSkip = 0;
		if (IPhysicalEntity* p = pMe ? pMe->GetEntity()->GetPhysics() : 0)
			skip[nSkip++] = p;
		if (IPhysicalEntity* p = HeldPhysics(pMe))
			skip[nSkip++] = p;
		static const float s_heights[] = { 0.65f, 1.15f, 1.65f };
		for (int i = 0; i < 3; ++i)
		{
			primitives::sphere ball;
			ball.center = from + Vec3(0, 0, s_heights[i]);
			ball.r = radius;
			geom_contact* pContact = 0;
			const float hit = gEnv->pPhysicalWorld->PrimitiveWorldIntersection(ball.type, &ball, dir, ent_static, &pContact, 0,
				WALK_GEOM, 0, 0, 0, skip, nSkip);
			if (hit > 0.0f && pContact)
				return false;
		}
		Vec3 side(dir.y, -dir.x, 0);
		side.NormalizeSafe(Vec3(1, 0, 0));
		for (int i = 0; i < 6 && heavyThings; ++i)
		{
			const Vec3 at = from + Vec3(0, 0, i < 3 ? 0.65f : 1.25f) + side * (radius * (float)(i % 3 - 1));
			ray_hit hit;
			if (gEnv->pPhysicalWorld->RayWorldIntersection(at, dir, ent_rigid | ent_sleeping_rigid, WALK_GEOM, &hit, 1, skip, nSkip)
				&& hit.pCollider && Heavy(hit.pCollider))
				return false;
		}
		return true;
	}

	// the way to go when something is in the way right ahead: the nearest
	// direction to the wanted one the body walks free for a couple of
	// metres (the same side as last time first: no dithering left and
	// right). Looked at again a few times a second
	Vec3 Steer(CPlayer* pMe, const Vec3& pos, const Vec3& dir)
	{
		static float s_side = 1.0f;
		static float s_at = -100.0f;
		static Vec3 s_pos(ZERO), s_in(ZERO), s_out(ZERO);
		if (Now() - s_at < 0.15f && s_in.Dot(dir) > 0.995f && Dist2D(s_pos, pos) < 0.3f)
			return s_out;
		static const float s_angles[] = { 0.0f, 0.4f, 0.8f, 1.2f, 1.6f, 2.0f, 2.4f };
		Vec3 out = dir;
		bool found = false;
		for (int i = 0; i < 7 && !found; ++i)
			for (int k = 0; k < (i ? 2 : 1) && !found; ++k)
			{
				const float a = s_angles[i] * (k ? -s_side : s_side);
				const float c = cosf(a), sn = sinf(a);
				const Vec3 d(dir.x * c - dir.y * sn, dir.x * sn + dir.y * c, 0);
				// (the probe's end on the ground there: a stair is no wall)
				Vec3 end = pos + d * 1.8f;
				ray_hit ground;
				IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics();
				if (gEnv->pPhysicalWorld->RayWorldIntersection(end + Vec3(0, 0, 1.5f), Vec3(0, 0, -3.0f), ent_static | ent_terrain, WALK_GEOM, &ground, 1,
					&pSelf, pSelf ? 1 : 0) && ground.pt.z - pos.z < 0.6f)
					end.z = std::max(pos.z, ground.pt.z);
				if (ClearWay(pMe, pos, end))
				{
					if (i)
						s_side = k ? -s_side : s_side;
					out = d;
					found = true;
				}
			}
		s_at = Now();
		s_pos = pos;
		s_in = dir;
		s_out = out;
		return out;
	}

	// ------------------------------------------------------------------
	// a way round close by, found on its own: half-metre squares around it
	// (the ground's height in each, whether the body fits there) searched
	// for the shortest walk. For what the host's navigation leaves out or
	// cannot know: fence posts, bins, rocks, a parked truck, a pallet
	const float GRID_CELL = 0.5f;
	struct SGrid
	{
		float x0, y0, z;                   // the corner, the height it looks from
		bool under;                        // the place is under the terrain (a tunnel, a pipe): the ground is the floor there
		float cell;                        // the squares' size (0.5 m; 0.25 m to look again close by)
		int n;                             // squares a side
		std::vector<signed char> state;    // -1 not looked at yet, 0 the body does not fit, 1 it does
		std::vector<float> ground;         // the ground's height
		std::vector<float> slope;          // the ground's normal's z there (1 flat)
		std::vector<unsigned char> cost;   // 1, more where a loose thing is pushed aside
		std::vector<AABB> light;           // loose things pushed aside (walked round if it can)
		std::vector<IPhysicalEntity*> skip;   // not in the way: itself, those loose things, bodies lying there
		std::vector<unsigned char> why;    // why the body does not fit (EGridWhy)
		SGrid(): x0(0), y0(0), z(0), under(false), cell(GRID_CELL), n(0) {}
	} s_grid;
	// why a square is not walked on (for the log: what keeps it in)
	enum EGridWhy { eGW_None, eGW_NoGround, eGW_Knee, eGW_Waist, eGW_Chest, eGW_Step };

	// a step up or down from one square to the next the body takes (a stair
	// is no wall: 0.5 m on half-metre squares)
	float GridStep(bool diag)
	{
		const float step = 0.25f + 0.5f * s_grid.cell;
		return diag ? step * 1.4f : step;
	}

	// from one square to the next (both looked at): the step is one the body
	// takes (its own tolerance for a straight step: straightened ways had the
	// diagonal's for every pair, 54 degrees, and a river bank it could not
	// walk up was a way, 2026-10-23)
	// (not up onto ground steeper than the body walks: 45 degrees and more it
	// slides back. Under the rock below Tank's AA gun its own ways went up a
	// face of 45-68 degrees in steps a square each could take; it pressed
	// there a minute, the user's game of 2026-11-02. Down is walked)
	const float GRID_SLOPE_COS = 0.70f;   // ~45.5 degrees, the body's slide
	int s_gridSlopeRefused = 0;           // steps up a slope refused in this search
	bool GridStepOk(int from, int to, bool diag)
	{
		const SGrid& g = s_grid;
		if (!OldMove() && g.slope[to] < GRID_SLOPE_COS && g.ground[to] > g.ground[from] + 0.25f)
		{
			++s_gridSlopeRefused;
			return false;
		}
		return fabsf(g.ground[to] - g.ground[from]) <= GridStep(diag);
	}

	// the squares around a place (it stands in the middle of one)
	void GridBegin(CPlayer* pMe, const Vec3& center, float radius, float cell = GRID_CELL)
	{
		SGrid& g = s_grid;
		g.cell = cell;
		g.n = 2 * std::max(2, (int)(radius / cell)) + 1;
		g.x0 = center.x - g.n * cell * 0.5f;
		g.y0 = center.y - g.n * cell * 0.5f;
		g.z = center.z;
		g.under = center.z < gEnv->p3DEngine->GetTerrainElevation(center.x, center.y) - 3.0f;
		g.state.assign(g.n * g.n, -1);
		g.ground.assign(g.n * g.n, center.z);
		g.slope.assign(g.n * g.n, 1.0f);
		s_gridSlopeRefused = 0;
		g.cost.assign(g.n * g.n, 1);
		g.why.assign(g.n * g.n, eGW_None);
		g.light.clear();
		g.skip.clear();
		if (IPhysicalEntity* p = pMe ? pMe->GetEntity()->GetPhysics() : 0)
			g.skip.push_back(p);
		if (IPhysicalEntity* p = HeldPhysics(pMe))
			g.skip.push_back(p);
		IPhysicalEntity** list = 0;
		const float size = g.n * cell;
		const int count = gEnv->pPhysicalWorld->GetEntitiesInBox(Vec3(g.x0, g.y0, g.z - 6.0f), Vec3(g.x0 + size, g.y0 + size, g.z + 6.0f),
			list, ent_rigid | ent_sleeping_rigid);
		for (int i = 0; i < count; ++i)
		{
			// a heavy one is in the way as it is (a truck standing askew),
			// a light one is pushed aside, a body lying there is no obstacle
			if (Heavy(list[i]) && list[i]->GetType() != PE_ARTICULATED)
				continue;
			if (std::find(g.skip.begin(), g.skip.end(), list[i]) == g.skip.end())
				g.skip.push_back(list[i]);
			pe_status_pos sp;
			if (list[i]->GetType() != PE_ARTICULATED && list[i]->GetStatus(&sp))
				g.light.push_back(AABB(sp.pos + sp.BBox[0] - Vec3(0.3f, 0.3f, 0.0f), sp.pos + sp.BBox[1] + Vec3(0.3f, 0.3f, 0.0f)));
		}
	}

	// the body fits on that square (looked at once: the ground's height,
	// then a ball at the knees, the waist, the chest)
	bool GridFree(int cx, int cy)
	{
		SGrid& g = s_grid;
		if (cx < 0 || cy < 0 || cx >= g.n || cy >= g.n)
			return false;
		const int i = cy * g.n + cx;
		if (g.state[i] >= 0)
			return g.state[i] == 1;
		g.state[i] = 0;
		const float x = g.x0 + (cx + 0.5f) * g.cell, y = g.y0 + (cy + 0.5f) * g.cell;
		// (not from the terrain under it: in the rail tunnel of Onslaught all squares lay on
		// the mountain 215 m above, a way "found" there led through the tank, 2026-10-31)
		const float top = (g.under ? g.z : std::max(g.z, gEnv->p3DEngine->GetTerrainElevation(x, y))) + 2.0f;
		IPhysicalEntity** pSkip = g.skip.empty() ? 0 : &g.skip[0];
		const int nSkip = (int)g.skip.size();
		ray_hit hit;
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(x, y, top), Vec3(0, 0, -8.0f), ent_static | ent_terrain, WALK_GEOM, &hit, 1,
			pSkip, nSkip))
		{
			g.why[i] = eGW_NoGround;
			return false;
		}
		g.ground[i] = hit.pt.z;
		g.slope[i] = hit.n.z;
		for (int k = 0; k < 3; ++k)
		{
			primitives::sphere ball;
			ball.center = Vec3(x, y, hit.pt.z + 0.65f + 0.5f * k);
			ball.r = 0.3f;
			if (gEnv->pPhysicalWorld->PrimitiveWorldIntersection(ball.type, &ball, Vec3(ZERO), ent_static | ent_rigid | ent_sleeping_rigid, 0, 0,
				WALK_GEOM, 0, 0, 0, pSkip, nSkip) > 0.0f)
			{
				g.why[i] = (unsigned char)(eGW_Knee + k);
				return false;
			}
		}
		const Vec3 mid(x, y, hit.pt.z + 0.8f);
		for (size_t k = 0; k < g.light.size(); ++k)
			if (g.light[k].IsContainPoint(mid))
				g.cost[i] = 4;
		g.state[i] = 1;
		return true;
	}

	int GridIndex(const Vec3& p)
	{
		const SGrid& g = s_grid;
		const int cx = (int)floorf((p.x - g.x0) / g.cell), cy = (int)floorf((p.y - g.y0) / g.cell);
		return cx < 0 || cy < 0 || cx >= g.n || cy >= g.n ? -1 : cy * g.n + cx;
	}

	// a straight walk over the squares between two places: each of them
	// free, no step up or down too high
	bool GridLine(const Vec3& a, const Vec3& b)
	{
		SGrid& g = s_grid;
		const int steps = std::max(1, (int)(Dist2D(a, b) / (g.cell * 0.5f)));
		int prev = -1;
		for (int s = 0; s <= steps; ++s)
		{
			const int i = GridIndex(a + (b - a) * ((float)s / (float)steps));
			if (i < 0 || !GridFree(i % g.n, i / g.n))
				return false;
			if (prev >= 0 && prev != i && !GridStepOk(prev, i, prev % g.n != i % g.n && prev / g.n != i / g.n))
				return false;
			prev = i;
		}
		return true;
	}

	// a ball the width of the body swept between two places at the knees,
	// the waist and the chest against what does not move or is heavy (a
	// door at an angle to the squares: both squares beside a diagonal step
	// through it touch its frame, the step itself does not)
	bool GridSweep(const Vec3& a, const Vec3& b, float radius)
	{
		SGrid& g = s_grid;
		IPhysicalEntity** pSkip = g.skip.empty() ? 0 : &g.skip[0];
		const int nSkip = (int)g.skip.size();
		const float base = std::max(a.z, b.z);
		Vec3 dir = b - a;
		dir.z = 0;
		for (int k = 0; k < 3; ++k)
		{
			primitives::sphere ball;
			ball.center = Vec3(a.x, a.y, base + 0.65f + 0.5f * k);
			ball.r = radius;
			geom_contact* pContact = 0;
			if (gEnv->pPhysicalWorld->PrimitiveWorldIntersection(ball.type, &ball, dir, ent_static | ent_rigid | ent_sleeping_rigid, &pContact, 0,
				WALK_GEOM, 0, 0, 0, pSkip, nSkip) > 0.0f && pContact)
				return false;
		}
		return true;
	}

	// what keeps it in, round where it stands (for the log): the squares
	// next to it it does not fit on, and why
	string GridWhyAround(const Vec3& pos)
	{
		const SGrid& g = s_grid;
		const int i = GridIndex(pos);
		if (i < 0)
			return "";
		int counts[6] = { 0, 0, 0, 0, 0, 0 };
		const int cx = i % g.n, cy = i / g.n;
		for (int dy = -1; dy <= 1; ++dy)
			for (int dx = -1; dx <= 1; ++dx)
			{
				const int nx = cx + dx, ny = cy + dy;
				if ((dx || dy) && nx >= 0 && ny >= 0 && nx < g.n && ny < g.n && g.state[ny * g.n + nx] == 0)
					++counts[g.why[ny * g.n + nx]];
			}
		static const char* const s_names[] = { "", "no ground", "at the knees", "at the waist", "at the chest", "a step" };
		string out;
		for (int k = 1; k < 6; ++k)
			if (counts[k])
				out += string().Format("%s%d %s", out.empty() ? "" : ", ", counts[k], s_names[k]);
		return out;
	}

	// the shortest walk over the squares from where it stands to a place
	// (or to the square nearest to it it gets to: the place may be off the
	// squares or in a wall), only the corners of it; false: none
	bool GridPath(const Vec3& from, const Vec3& to, std::vector<Vec3>& out, int* pLooked = 0, bool* pFound = 0)
	{
		out.clear();
		if (pFound)
			*pFound = false;
		SGrid& g = s_grid;
		const int n = g.n;
		const int start = GridIndex(from);
		if (start < 0)
			return false;
		// where it is, it fits (pressed against a fence a ball may touch it)
		if (!GridFree(start % n, start / n))
		{
			g.state[start] = 1;
			g.ground[start] = from.z;
		}
		const float cell = g.cell;
		const float edge = cell * 0.5f;
		const Vec3 goal(clamp_tpl(to.x, g.x0 + edge, g.x0 + n * cell - edge), clamp_tpl(to.y, g.y0 + edge, g.y0 + n * cell - edge), to.z);
		const int target = GridIndex(goal);
		const int tx = target % n, ty = target / n;
		struct SOpen
		{
			float f;
			int i;
			bool operator<(const SOpen& o) const { return f > o.f; }
		};
		std::vector<float> cost(n * n, 1e9f);
		std::vector<int> back(n * n, -1);
		std::vector<bool> closed(n * n, false);
		std::priority_queue<SOpen> open;
		#define COOP_GRID_H(i) (cell * (float)(std::max(abs((i) % n - tx), abs((i) / n - ty)) + 0.414f * std::min(abs((i) % n - tx), abs((i) / n - ty))))
		cost[start] = 0.0f;
		const SOpen o0 = { COOP_GRID_H(start), start };
		open.push(o0);
		int best = start, looked = 0;
		float bestH = COOP_GRID_H(start);
		const float startH = bestH;
		bool found = false;
		static const int s_dx[] = { 1, -1, 0, 0, 1, 1, -1, -1 };
		static const int s_dy[] = { 0, 0, 1, -1, 1, -1, 1, -1 };
		while (!open.empty() && looked < 4000)
		{
			const SOpen cur = open.top();
			open.pop();
			if (closed[cur.i])
				continue;
			closed[cur.i] = true;
			++looked;
			if (cur.i == target)
			{
				found = true;
				best = target;
				break;
			}
			const float h = COOP_GRID_H(cur.i);
			if (h < bestH)
			{
				bestH = h;
				best = cur.i;
			}
			const int cx = cur.i % n, cy = cur.i / n;
			for (int k = 0; k < 8; ++k)
			{
				const int nx = cx + s_dx[k], ny = cy + s_dy[k];
				const bool diag = k >= 4;
				if (!GridFree(nx, ny))
					continue;
				const int ni = ny * n + nx;
				if (closed[ni] || !GridStepOk(cur.i, ni, diag))
					continue;
				// (a diagonal step past a corner: both squares beside it free,
				// or the body's sweep through it free: a door at an angle)
				if (diag && (!GridFree(nx, cy) || !GridFree(cx, ny))
					&& !GridSweep(Vec3(g.x0 + (cx + 0.5f) * cell, g.y0 + (cy + 0.5f) * cell, g.ground[cur.i]),
						Vec3(g.x0 + (nx + 0.5f) * cell, g.y0 + (ny + 0.5f) * cell, g.ground[ni]), 0.3f))
					continue;
				const float c = cost[cur.i] + (diag ? 1.414f : 1.0f) * cell * (float)g.cost[ni];
				if (c < cost[ni])
				{
					cost[ni] = c;
					back[ni] = cur.i;
					const SOpen on = { c + COOP_GRID_H(ni), ni };
					open.push(on);
				}
			}
		}
		#undef COOP_GRID_H
		if (pLooked)
			*pLooked = looked;
		if (pFound)
			*pFound = found;
		// not there, and nowhere a metre nearer to it either
		if (!found && bestH > startH - 1.0f)
			return false;
		std::vector<Vec3> cells;
		for (int i = best; i >= 0; i = back[i])
			cells.push_back(Vec3(g.x0 + (i % n + 0.5f) * cell, g.y0 + (i / n + 0.5f) * cell, g.ground[i]));
		std::reverse(cells.begin(), cells.end());
		// the corners: from each to the farthest one in a straight walk
		Vec3 at = from;
		for (size_t i = 1; i < cells.size(); )
		{
			size_t reach = i;
			for (size_t j = cells.size() - 1; j > i; --j)
				if (GridLine(at, cells[j]) && GridSweep(at, cells[j], 0.36f))
				{
					reach = j;
					break;
				}
			out.push_back(cells[reach]);
			at = cells[reach];
			i = reach + 1;
		}
		return !out.empty();
	}

	// asks the host's game for a way there (its AI navigation knows the
	// walls, rocks, houses); the answer comes as OnPath
	void AskPath(const Vec3& goal)
	{
		if (Now() < s_bot.pathAskAt)
			return;
		s_bot.pathAskAt = Now() + 3.0f;
		s_bot.pathAskGoal = goal;
		string where;
		where.Format("%.1f %.1f %.1f", goal.x, goal.y, goal.z);
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->CoopSendSyncToServer(15, 5, 0, where.c_str(), "", 0, 0.0f);
	}

	// where a downed teammate lies that it fights for: no cover farther from
	// him than that, no fall back away from him (it fell back 22-26 m from
	// the host it was about to revive and died, everybody down; the user's
	// game of 2026-10-21). Set by the revive each frame
	Vec3 s_tether(ZERO);
	float s_tetherRadius = 0.0f;


	void BadCover(const Vec3& at, bool shot = false)
	{
		const SBadCover b = { at, Now(), shot };
		s_badCovers.push_back(b);
		while (s_badCovers.size() > 4 || (!s_badCovers.empty() && Now() - s_badCovers.front().when > 60.0f))
			s_badCovers.erase(s_badCovers.begin());
	}


	void RecentShooters(float within, std::vector<IActor*>& out);

	// asks the host's game for cover from an enemy: a place close by out of
	// its sight that it can walk to (the answer comes as OnPath, op 1)
	// (targetFirst: a place with a shot at him above all, the host's search
	// takes its peek at the first one named)
	void AskCover(IActor* pThreat, bool open = false, bool targetFirst = false)
	{
		if (Now() < s_bot.coverAskAt || !pThreat || (s_pNoCover && s_pNoCover->GetIVal()))
			return;
		// (shot in two covers within 20 s: none for 8 s after the last - down
		// where it is, shooting back; not from cover to cover along a railing
		// in their fire, the review. Covers it found no way to say nothing of
		// their rounds)
		{
			int recent = 0;
			float last = -100.0f;
			for (size_t i = 0; i < s_badCovers.size(); ++i)
				if (s_badCovers[i].shot && Now() - s_badCovers[i].when < 20.0f)
				{
					++recent;
					last = max(last, s_badCovers[i].when);
				}
			if (recent >= 2 && Now() - last < 8.0f)
				return;
		}
		s_bot.coverAskAt = Now() + 4.0f;
		s_bot.coverOpenAsk = open;
		// "A,B|C,D": the cover must hide it from A and B - those who hit it
		// in the last 3 s, the newest first (or the target first: a place
		// with a shot at him) - C and D only count: who hit it before, the
		// one it fights. It hid from one while the one it fought hit it 7
		// times from 25 m, the user's game of 2026-10-21. "@x,y,z,r": none
		// farther from a downed teammate it fights for
		std::vector<IActor*> recent, older, hard, soft;
		RecentShooters(3.0f, recent);
		RecentShooters(6.0f, older);
		if (targetFirst)
			hard.push_back(pThreat);
		for (size_t i = 0; i < recent.size() && hard.size() < 3; ++i)
			if (std::find(hard.begin(), hard.end(), recent[i]) == hard.end())
				hard.push_back(recent[i]);
		for (size_t i = 0; i < older.size() && soft.size() < 2; ++i)
			if (std::find(hard.begin(), hard.end(), older[i]) == hard.end())
				soft.push_back(older[i]);
		if (std::find(hard.begin(), hard.end(), pThreat) == hard.end() && std::find(soft.begin(), soft.end(), pThreat) == soft.end())
			(hard.empty() ? hard : soft).push_back(pThreat);
		string names;
		for (size_t i = 0; i < hard.size(); ++i)
			names += (i ? "," : "") + string(hard[i]->GetEntity()->GetName());
		names += "|";
		for (size_t i = 0; i < soft.size(); ++i)
			names += (i ? "," : "") + string(soft[i]->GetEntity()->GetName());
		for (size_t i = 0, n = 0; i < s_badCovers.size(); ++i)
			if (Now() - s_badCovers[i].when < 60.0f)
				names += string().Format("%s%.1f,%.1f,%.1f", n++ ? ";" : "!", s_badCovers[i].at.x, s_badCovers[i].at.y, s_badCovers[i].at.z);
		if (s_tetherRadius > 0.0f)
			names += string().Format("@%.1f,%.1f,%.1f,%.1f", s_tether.x, s_tether.y, s_tether.z, s_tetherRadius);
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->CoopSendSyncToServer(15, 6, 0, names.c_str(), "", 0, 0.0f);
	}

	// the length of a walk from here along points
	float WayLeftOf(const Vec3& pos, const std::vector<Vec3>& points)
	{
		float left = 0.0f;
		Vec3 at = pos;
		for (size_t i = 0; i < points.size(); ++i)
		{
			left += Dist2D(at, points[i]);
			at = points[i];
		}
		return left;
	}

	float WayLeft(const Vec3& pos, const Vec3& to);

	// the way left to its cover: MoveTo's own (its squares' way round a car, a
	// fence) when it went there a moment ago; a while not looked at: the count
	// of no nearer starts again (it followed the host off a cover it had, and
	// gave that cover up the moment it fought again, the review)
	float CoverLeft(const Vec3& pos)
	{
		const float now = Now();
		static bool s_fromMove = false;
		const bool fromMove = now - s_bot.moveLeftAt < 0.5f && Dist2D(s_bot.moveLeftFor, s_bot.cover) < 0.5f;
		float left = Dist2D(s_bot.cover, pos) <= 0.8f ? 0.0f : fromMove ? s_bot.moveLeft : WayLeft(pos, s_bot.cover);
		// (and when the measure changes: from the straight line to MoveTo's way
		// round the car)
		if (now - s_bot.coverTrackAt > 0.5f || fromMove != s_fromMove)
		{
			s_bot.coverBest = left;
			s_bot.coverBestAt = now;
		}
		s_bot.coverTrackAt = now;
		s_fromMove = fromMove;
		return left;
	}

	// a vehicle shot half to pieces (the host's figure) within 8 m of its
	// cover: no cover there any more - the soldiers shoot it till it blows,
	// as FindCover leaves such places out; the host's game said so only at
	// the ask, it sat on by the jeep while they shot it (the review of
	// 2026-10-26). Looked at twice a second
	bool StandsStill(IVehicle* pVehicle);
	bool Flies(IVehicle* pVehicle);

	// a vehicle shot that far to pieces (the host's figure) within that much
	// of there: one standing on the ground about as high (one driving past,
	// a helicopter overhead is no bomb by its cover, the review)
	bool WreckBy(IVehicle* pV, const Vec3& at, float radius, float wear)
	{
		const Vec3 there = pV->GetEntity()->GetWorldPos();
		return !Wrecked(pV) && Dist2D(there, at) < radius && fabsf(there.z - at.z) < 4.0f && DamageOf(pV) > wear && StandsStill(pV) && !Flies(pV);
	}

	IVehicle* WreckNear(const Vec3& at, float radius, float wear)
	{
		IVehicleIteratorPtr pVs = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pV = pVs->Next())
			if (WreckBy(pV, at, radius, wear))
				return pV;
		return 0;
	}

	// (7.5 m: a little inside the host's 8 m, its cover comes rounded)
	IVehicle* CoverByWreck()
	{
		static float s_at = -100.0f;
		static Vec3 s_for(ZERO);
		static EntityId s_found = 0;
		if (Now() - s_at < 0.5f && s_for.GetDistance(s_bot.cover) < 0.3f)
		{
			IVehicle* pKept = s_found ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(s_found) : 0;
			return pKept && !Wrecked(pKept) ? pKept : 0;
		}
		s_at = Now();
		s_for = s_bot.cover;
		IVehicle* pFound = WreckNear(s_bot.cover, 7.5f, 0.5f);
		s_found = pFound ? pFound->GetEntityId() : 0;
		return pFound;
	}

	// the way left to the goal along the way it has (none: straight there)
	float WayLeft(const Vec3& pos, const Vec3& to)
	{
		const std::vector<Vec3>& path = s_bot.path;
		if (path.empty() || Dist2D(s_bot.pathGoal, to) >= 4.0f)
			return Dist2D(pos, to);
		float left = Dist2D(pos, path[0]);
		for (size_t i = 1; i < path.size(); ++i)
			left += Dist2D(path[i - 1], path[i]);
		return left + Dist2D(path.back(), to);
	}

	// the point of the way to walk to now (or the goal itself)
	Vec3 Waypoint(CPlayer* pMe, const Vec3& pos, const Vec3& to, float dist, bool blocked)
	{
		std::vector<Vec3>& path = s_bot.path;
		const bool trail = OnTrail(to);
		bool fresh = !path.empty() && ((Now() - s_bot.pathAt < 12.0f && Dist2D(s_bot.pathGoal, to) < 4.0f) || trail);
		// a way many times the straight line, close by: not followed (from
		// behind a hut's wall the host's navigation sent it 800 m round for
		// the 15 m to the door; it ran 60 m off before it turned back)
		// (also within 10 m: by the tank in the tunnel the navigation's one point was on
		// the mountain, 186 m for 2 m straight; it went out to 10 m, was turned back
		// there, and so round and round for a minute by the host it was to revive; a way
		// by a door close by is far under this)
		if (fresh && dist < 40.0f && !trail)
		{
			const float way = WayLeft(pos, to);
			// (once for a goal: its own squares found none since, the long way
			// is the way; else a goto to a walled place never got there)
			static float s_rejectedAt = -100.0f;
			static Vec3 s_rejectedFor(ZERO);
			// (taken once its own squares found no way to this goal since the
			// rejection, and kept for it: a plan toward one of the host's
			// points found and the way was dropped again at the first post.
			// A plan of its own that finds the goal ends that, MoveTo. The
			// plan in the same frame as the rejection counts: 0.5 s slack)
			const bool latched = Dist2D(s_bot.longWayFor, to) < 4.0f && Now() - s_bot.longWayAt < 120.0f;
			const bool triedOwn = latched || (Dist2D(s_rejectedFor, to) < 4.0f && Dist2D(s_bot.ownNoneFor, to) < 4.0f
				&& s_bot.ownNoneAt > s_rejectedAt - 0.5f && Now() - s_bot.ownNoneAt < 30.0f);
			if (way > 4.0f * dist + 60.0f && triedOwn)
			{
				// (moved along with the goal: the one it follows walks on)
				if (!latched)
					s_bot.longWayAt = Now();
				s_bot.longWayFor = to;
				static float s_takenToldAt = -100.0f;
				if (Now() - s_takenToldAt > 20.0f)
				{
					Event("the host's way there is %.0f m for %.0f m straight, its own squares found none: the long way", way, dist);
					s_takenToldAt = Now();
				}
			}
			else if (way > 4.0f * dist + 60.0f)
			{
				if (!(Dist2D(s_rejectedFor, to) < 4.0f && Now() - s_rejectedAt < 30.0f))
				{
					s_rejectedAt = Now();
					s_rejectedFor = to;
				}
				static float s_toldAt = -100.0f;
				static Vec3 s_toldFor(ZERO);
				if (Now() - s_toldAt > 20.0f || Dist2D(s_toldFor, to) > 4.0f)
				{
					Event("the host's way there is %.0f m for %.0f m straight: its own way round instead", way, dist);
					s_toldAt = Now();
					s_toldFor = to;
				}
				path.clear();
				fresh = false;
			}
		}
		if (!fresh)
		{
			path.clear();
			// also close by: an item behind a container's wall is 1 m away
			// and the way in is round by the door
			if (blocked)
				AskPath(to);
			return to;
		}
		// the way starts where the host's game has it (a little off, maybe):
		// from the point nearest to it, and on past every one reached. The
		// goal itself (the way's last point) is not one of them: next to it
		// on the wrong side of a wall, the way round would be thrown away
		// (not along the leader's trail: it doubles back round a rock, a point
		// behind the rock is the nearest)
		size_t nearest = 0;
		for (size_t i = 1; i + 1 < path.size() && !trail; ++i)
			if (Dist2D(path[i], pos) < Dist2D(path[nearest], pos))
				nearest = i;
		path.erase(path.begin(), path.begin() + nearest);
		// a point is passed when it is reached, or when it is behind and the
		// next one is in a straight walk (a door's point dropped a metre
		// before it left the walk to the next one grazing the frame)
		while (!path.empty() && (Dist2D(path[0], pos) < 0.5f
			|| (path.size() > 1 && Dist2D(path[0], pos) < 1.5f && (pos - path[0]).Dot(path[1] - path[0]) > 0.0f && ClearWay(pMe, pos, path[1], 0.38f))))
			path.erase(path.begin());
		// the farthest of the next points the body walks to straight (the
		// corner of a fence is walked round, not cut)
		if (Now() >= s_bot.wayCheckAt || s_bot.wayCheckPath != s_bot.pathAt)
		{
			s_bot.wayCheckAt = Now() + 0.25f;
			s_bot.wayCheckPath = s_bot.pathAt;
			for (size_t k = std::min(path.size(), (size_t)6); k-- > 1; )
				if (Dist2D(path[k], pos) < 25.0f && ClearWay(pMe, pos, path[k], 0.38f))
				{
					path.erase(path.begin(), path.begin() + k);
					break;
				}
		}
		if (path.empty() || (!blocked && dist < 6.0f))
			return to;
		// a fresh way now and then (it moves on, so does the one it goes to;
		// not along the leader's trail)
		if (Now() - s_bot.pathAt > 4.0f && !trail)
			AskPath(to);
		return path[0];
	}

	// a way to there along the leader's trail: from a point of it close by it
	// walks to straight, along it to its point at the goal (the latest), the
	// goal. Thinned to a point every 1.5 m (Waypoint walks the straight bits)
	bool TrailWay(CPlayer* pMe, const Vec3& pos, const Vec3& goal, std::vector<Vec3>& out)
	{
		const std::vector<Vec3>& t = s_walk.trail;
		out.clear();
		if (t.size() < 3)
			return false;
		int i1 = -1;
		for (int i = (int)t.size() - 1; i >= 0 && i1 < 0; --i)
			if (Dist2D(t[i], goal) < 6.0f && fabsf(t[i].z - goal.z) < 3.0f)
				i1 = i;
		if (i1 < 0)
			return false;
		std::vector<float> along(t.size(), 0.0f);
		for (size_t i = 1; i < t.size(); ++i)
			along[i] = along[i - 1] + Dist2D(t[i - 1], t[i]);
		std::vector<std::pair<float, int> > byPos;
		for (int i = 0; i < (int)t.size(); ++i)
		{
			const float d = Dist2D(t[i], pos);
			if (d < 25.0f && fabsf(t[i].z - pos.z) < 2.5f)
				byPos.push_back(std::make_pair(d, i));
		}
		std::sort(byPos.begin(), byPos.end());
		// (the walk along it shortest; a few straight walks looked at)
		int i0 = -1, looked = 0;
		float best = 1e9f;
		for (size_t k = 0; k < byPos.size() && looked < 8; ++k)
		{
			const int i = byPos[k].second;
			const float cost = byPos[k].first + fabsf(along[i1] - along[i]);
			if (cost >= best)
				continue;
			++looked;
			if (byPos[k].first > 1.0f && !ClearWay(pMe, pos, t[i]))
				continue;
			best = cost;
			i0 = i;
		}
		if (i0 < 0 || i0 == i1)
			return false;
		const float straight = Dist2D(pos, goal);
		if (best > std::max(3.0f * straight, straight + 60.0f))
			return false;
		const int step = i1 > i0 ? 1 : -1;
		for (int i = i0; ; i += step)
		{
			if (out.empty() || Dist2D(out.back(), t[i]) >= 1.5f || i == i1)
				out.push_back(t[i]);
			if (i == i1)
				break;
		}
		out.push_back(goal);
		return true;
	}

	// pinned: within 4 m for long however its ways change (each new way, each
	// plan of its own starts the count of "no nearer" again: under the rock
	// below the host lying up there it stood 80 s and nothing that follows a
	// stall ever came, the user's game of 2026-11-02). Along the leader's own
	// trail then: he walked there, round the rock. Pinned on the trail: off it
	void PinnedStep(CPlayer* pMe, const Vec3& pos, const Vec3& to, float dist, bool mayCatchUp, const char* toName)
	{
		if (OldMove())
			return;
		const float now = Now();
		// (two ways to be pinned: within 4 m for a while, or going to and fro over
		// more and no nearer to the goal - under the rock it paced 10 m along it)
		if (Dist2D(s_walk.anchor, pos) > 4.0f || fabsf(s_walk.anchor.z - pos.z) > 2.5f || Dist2D(s_walk.anchorFor, to) > 15.0f || now - s_walk.anchorSeen > 1.5f)
		{
			s_walk.anchor = pos;
			s_walk.anchorFor = to;
			s_walk.anchorSince = now;
		}
		if (Dist2D(s_walk.bestFor, to) > 15.0f || now - s_walk.anchorSeen > 1.5f || dist < s_walk.best - 3.0f)
		{
			s_walk.bestFor = to;
			s_walk.best = dist;
			s_walk.bestAt = now;
		}
		s_walk.anchorSeen = now;
		// (after the one it follows 12 s, not in a fight: its catch-ups come from
		// 15-20 s on; to a downed teammate, to a place it goes 6 s)
		const float pin = mayCatchUp ? 12.0f : 6.0f;
		const bool inFight = now - s_bot.hitAt < 5.0f || (s_bot.enemy && now - s_bot.enemySeenAt < 3.0f);
		const bool pinned = now - s_walk.anchorSince > pin || now - s_walk.bestAt > pin * 2.0f;
		if (dist < 8.0f || !pinned || s_bot.climbUntil > 0.0f || (mayCatchUp && inFight))
			return;
		s_walk.anchorSince = now;
		s_walk.bestAt = now;
		const char* name = toName && *toName ? toName : "where it goes";
		if (OnTrail(to))
		{
			s_walk.trailUntil = -100.0f;
			s_walk.trailFailFor = to;
			s_walk.trailFailAt = now;
			Event("pinned %.0f s on the leader's trail to %s: off it", pin, name);
			return;
		}
		if (Dist2D(s_walk.trailFailFor, to) < 6.0f && now - s_walk.trailFailAt < 60.0f)
			return;
		std::vector<Vec3> way;
		if (!TrailWay(pMe, pos, to, way))
			return;
		s_bot.path = way;
		s_bot.pathGoal = to;
		s_bot.pathAt = now;
		s_bot.local.clear();
		s_bot.progAt = now;
		s_walk.trailGoal = to;
		s_walk.trailUntil = now + 90.0f;
		s_walk.trailPathAt = s_bot.pathAt;
		Event("pinned %.0f s, %.0f m from %s: along the leader's own trail (%d points, %.0f m)", pin, dist, name, (int)way.size(), WayLeftOf(pos, way));
	}

	// something low right ahead to jump onto or over (a crate, a low wall);
	// not a fence or a wall: it only ended up on whatever stood next to it
	bool LowObstacleAhead(CPlayer* pMe, const Vec3& pos, const Vec3& dir)
	{
		IPhysicalEntity* pSkip = pMe->GetEntity()->GetPhysics();
		const int ents = ent_static | ent_rigid | ent_sleeping_rigid;
		ray_hit hit;
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 0.5f), dir * 1.2f, ents, WALK_GEOM, &hit, 1, &pSkip, pSkip ? 1 : 0))
			return false;
		// (a vehicle is nothing low to jump onto: a car's hood, the side of
		// the one it was to hide behind)
		IEntity* pHit = hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
		if (pHit && g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(pHit->GetId()))
			return false;
		return !gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 1.3f), dir * 1.6f, ents, WALK_GEOM, &hit, 1, &pSkip, pSkip ? 1 : 0);
	}

	float LedgeAhead(CPlayer* pMe, const Vec3& pos, const Vec3& dir, bool* pTerrain = 0);
	bool FenceAhead(CPlayer* pMe, const Vec3& pos, const Vec3& dir, float& height, float& thick, float& faceDist, Vec3& across, Vec3& face);

	// room over its head for the body to rise so high (a bridge's deck over a
	// river bank: a strength jump knocked its head on it)
	bool HeadRoom(CPlayer* pMe, const Vec3& pos, float rise)
	{
		IPhysicalEntity* pSkip = pMe->GetEntity()->GetPhysics();
		ray_hit hit;
		return !gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 1.9f), Vec3(0, 0, rise), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
			WALK_GEOM, &hit, 1, &pSkip, pSkip ? 1 : 0);
	}

	// up onto something the way goes onto (a container's floor, a ledge, a
	// bank): as a player does it, not one jump on the spot. A jump lifts the
	// feet 1.0 m, the strength mode's 4.7 m, and the body steps onto what is
	// 0.5 m higher; it gets there only pressing on into it all the time in
	// the air. It jumped once at a bank by the bridge, its way turned along
	// the bank or stopped in the air ("there"), rose 2 m and fell back, twice;
	// the user got up in armor jumping again and again (2026-10-23). Not
	// again where it failed twice lately: a way round then
	bool StartClimb(CPlayer* pMe, const Vec3& pos, const Vec3& dir, float rise, const char* why, bool terrain = false, float most = 2.8f, int mode = 0,
		const Vec3* pStart = 0)
	{
		const float now = Now();
		if (s_bot.climbUntil > 0.0f || rise < 0.45f || rise > most)
			return false;
		const bool samePlace = Dist2D(pos, s_bot.climbPlace) < 3.0f && now - s_bot.climbPlaceAt < 60.0f;
		if (samePlace && s_bot.climbFails >= 2)
			return false;
		CNanoSuit* pSuit = pMe->GetNanoSuit();
		// (a jump lifts the feet 1.0 m, less on a slope; the strength mode's
		// 4.7. Up a steep bank of the terrain a jump is tilted off it: four of
		// them fell back where one strength jump got up, 2026-10-23)
		const bool strength = rise > 1.0f || (terrain && rise > 0.6f);
		// (the energy back first, a few seconds: not jumps that fall short)
		if (strength && !(pSuit && pSuit->GetSuitEnergy() >= 90.0f))
			return false;
		// no room over its head here (a bridge's deck): a step along the face
		// to where there is, then up from there. From a take-off of its own
		// (up to the leader: FindWayUp): room there, under an eave also a
		// little toward the edge, or none
		Vec3 start = pStart ? *pStart : pos;
		if (pStart && (!HeadRoom(pMe, start, rise + 0.3f) || (mode && !HeadRoom(pMe, start + dir * 0.45f, rise + 0.5f))))
		{
			if (!samePlace || s_bot.climbFails == 0)
				Event("no room over its head to climb the %.1f m up to the edge", rise);
			if (!samePlace)
			{
				s_bot.climbPlace = pos;
				s_bot.climbFails = 0;
			}
			s_bot.climbPlaceAt = now;
			++s_bot.climbFails;
			return false;
		}
		if (!pStart && !HeadRoom(pMe, pos, rise + 0.3f))
		{
			const Vec3 along(dir.y, -dir.x, 0.0f);
			bool found = false;
			for (int k = 0; k < 4 && !found; ++k)
			{
				const Vec3 at = pos + along * ((k & 1) ? -1.0f : 1.0f) * (k < 2 ? 1.2f : 2.4f);
				const float there = LedgeAhead(pMe, at, dir);
				if (there > 0.0f && HeadRoom(pMe, at, there + 0.3f) && ClearWay(pMe, pos, at))
				{
					start = at;
					rise = there;
					found = true;
				}
			}
			if (!found)
			{
				if (!samePlace || s_bot.climbFails == 0)
					Event("no room over its head to climb the %.1f m in the way", rise);
				if (!samePlace)
				{
					s_bot.climbPlace = pos;
					s_bot.climbFails = 0;
				}
				s_bot.climbPlaceAt = now;
				++s_bot.climbFails;
				return false;
			}
		}
		s_bot.climbUntil = now + (strength ? 6.0f : 5.0f);
		s_bot.climbSince = now;
		s_bot.climbDir = dir;
		s_bot.climbDir.z = 0.0f;
		s_bot.climbDir.NormalizeSafe(Vec3(0, 1, 0));
		s_bot.climbFromZ = pStart ? start.z : pos.z;
		s_bot.climbRise = rise;
		s_bot.climbJumps = 0;
		s_bot.climbStart = start;
		s_bot.climbMode = mode;
		s_bot.climbOver = false;
		// (under an eave: from right at the take-off, no step back for a run)
		s_bot.climbPhase = Dist2D(start, pos) > 0.3f ? 3 : mode ? 1 : 0;
		s_bot.climbGroundAt = -1.0f;
		s_bot.climbPhaseAt = now;
		s_bot.climbStrength = strength;
		s_bot.climbWasAir = false;
		s_bot.climbSeenAt = now;
		s_bot.slidePressed = false;
		if (strength)
			s_bot.strengthJumpAt = now;
		Event("climbs %.1f m (%s)%s%s", rise, why, strength ? " with the strength" : "", mode ? ", straight up, on over the edge at the top" : s_bot.climbPhase == 3 && !pStart ? ", from a step along it (no room over its head here)" : "");
		return true;
	}

	// a climb under way: true while it takes the move (phase 0 a step back for
	// a run, 1 running in, then the jump held till it is off the ground, 2 in
	// the air pressing on). Up: done; fallen back: again, a few times
	bool ClimbStep(CPlayer* pMe, const Vec3& pos)
	{
		if (s_bot.climbUntil <= 0.0f)
			return false;
		const float now = Now();
		s_bot.climbSeenAt = now;
		// (shot at, an enemy seen, falling back: that first)
		if (now - s_bot.hitAt < 6.0f || s_bot.retreating || (s_bot.enemy && now - s_bot.enemySeenAt < 8.0f))
		{
			s_bot.climbUntil = 0.0f;
			s_bot.strengthJumpAt = -1.0f;
			return false;
		}
		const SActorStats* pStats = pMe->GetActorStats();
		const bool inAir = pStats && pStats->inAir > 0.05f;
		if (inAir)
			s_bot.climbGroundAt = -1.0f;
		else if (s_bot.climbGroundAt < 0.0f)
			s_bot.climbGroundAt = now;
		// (over a fence: down on the far side, about as high as it began)
		const float overBy = s_bot.climbOver ? (pos - s_bot.climbStart).Dot(s_bot.climbDir) : 0.0f;
		const bool beyond = s_bot.climbOver && overBy >= s_bot.climbOverDist && pos.z < s_bot.climbFromZ + 1.0f;
		// (up there and standing a moment: not partway up a bank, sliding back;
		// a roof's eave is a little lower than where it was measured)
		const bool up = (s_bot.climbOver ? beyond : pos.z >= s_bot.climbFromZ + s_bot.climbRise - (s_bot.climbMode ? 0.6f : 0.3f)) && s_bot.climbGroundAt >= 0.0f && now - s_bot.climbGroundAt > 0.3f;
		if (up)
		{
			if (s_bot.climbOver)
				Event("over the %.1f m in the way after %d jump%s (%.1f s)", s_bot.climbRise, s_bot.climbJumps, s_bot.climbJumps == 1 ? "" : "s", now - s_bot.climbSince);
			else
				Event("up %.1f m after %d jump%s (%.1f s)", pos.z - s_bot.climbFromZ, s_bot.climbJumps, s_bot.climbJumps == 1 ? "" : "s", now - s_bot.climbSince);
			s_bot.climbUntil = 0.0f;
			s_bot.strengthJumpAt = -1.0f;
			s_bot.progAt = now;
			s_bot.stuck = 0;
			return false;
		}
		CNanoSuit* pSuit = pMe->GetNanoSuit();
		const int most = s_bot.climbStrength ? 2 : 4;
		// (the energy gone for the strength jump: again when it is back, not a
		// failure here - two of those and it never climbed that bank again)
		if (s_bot.climbStrength && s_bot.climbPhase != 2 && !(pSuit && pSuit->GetSuitEnergy() >= 70.0f))
		{
			// (over a fence, a jump that fell back: a failure here, or it never
			// reaches its two and keeps the catch-up off for good, the review)
			if (s_bot.climbOver && s_bot.climbJumps > 0)
			{
				if (!(Dist2D(pos, s_bot.climbPlace) < 3.0f && now - s_bot.climbPlaceAt < 60.0f))
				{
					s_bot.climbPlace = pos;
					s_bot.climbFails = 0;
				}
				s_bot.climbPlaceAt = now;
				++s_bot.climbFails;
			}
			Event("waits for the suit's energy to climb the %.1f m", s_bot.climbRise);
			s_bot.climbUntil = 0.0f;
			s_bot.strengthJumpAt = -1.0f;
			s_bot.climbLookAt = now + 2.0f;
			return false;
		}
		if ((now >= s_bot.climbUntil || s_bot.climbJumps >= most) && s_bot.climbPhase != 2)
		{
			const bool samePlace = Dist2D(pos, s_bot.climbPlace) < 3.0f && now - s_bot.climbPlaceAt < 60.0f;
			if (!samePlace)
			{
				s_bot.climbPlace = pos;
				s_bot.climbFails = 0;
			}
			s_bot.climbPlaceAt = now;
			++s_bot.climbFails;
			Event("could not climb the %.1f m here (%d jump%s, %.1f s): a way round", s_bot.climbRise, s_bot.climbJumps, s_bot.climbJumps == 1 ? "" : "s",
				now - s_bot.climbSince);
			s_bot.climbUntil = 0.0f;
			s_bot.strengthJumpAt = -1.0f;
			s_bot.pathAt = -100.0f;
			return false;
		}
		if (s_bot.climbStrength)
			s_bot.strengthJumpAt = now;
		// (in the strength mode before the strength jump)
		const bool ready = !s_bot.climbStrength || (pSuit && pSuit->GetMode() == NANOMODE_STRENGTH);
		// (landed up there: still till that is sure, not a step back toward
		// the edge for another run, no jump again)
		const bool landedUp = !inAir && (s_bot.climbOver ? beyond : pos.z >= s_bot.climbFromZ + s_bot.climbRise - (s_bot.climbMode ? 0.6f : 0.3f));
		if (s_bot.climbPhase == 2 && landedUp)
		{
			s_ctl.moveDir.zero();
			s_ctl.jump = false;
			s_bot.climbWasAir = false;
			return true;
		}
		// (over a fence, landed on its top: on over the far edge)
		if (s_bot.climbOver && s_bot.climbPhase == 2 && !inAir && pos.z >= s_bot.climbFromZ + 1.0f && now < s_bot.climbUntil)
		{
			s_ctl.moveDir = s_bot.climbDir;
			s_ctl.jump = false;
			s_bot.climbWasAir = false;
			return true;
		}
		if (s_bot.climbPhase == 2)
		{
			// landed below: a step back, a run, a jump again (sliding down a
			// steep bank counts as the air: longer than a strength jump's 2 s)
			if ((!inAir && !s_bot.climbWasAir) || now - s_bot.climbPhaseAt > 2.3f)
			{
				s_bot.climbPhase = 0;
				s_bot.climbPhaseAt = now;
			}
		}
		else if (inAir && !s_bot.climbWasAir && s_bot.climbPhase == 1 && s_bot.climbPressed)
		{
			++s_bot.climbJumps;
			s_bot.climbPhase = 2;
			s_bot.climbPhaseAt = now;
			s_bot.climbPressed = false;
		}
		s_bot.climbWasAir = inAir;
		// (a run at it: a take-off pressed against a steep bank has no speed on
		// into it, the air adds little - up to the top's height a metre out,
		// then back down, again and again; a jump with a run got up)
		// (up to the leader: from the take-off itself, no run - a run in under
		// an eave takes the head into the roof's edge before the feet are over it)
		if (s_bot.climbMode && s_bot.climbPhase == 0)
		{
			s_bot.climbPhase = Dist2D(pos, s_bot.climbStart) > 0.4f ? 3 : 1;
			s_bot.climbPhaseAt = now;
			s_bot.climbPressed = false;
		}
		if (s_bot.climbPhase == 0 && (Dist2D(pos, s_bot.climbStart) > 1.4f || now - s_bot.climbPhaseAt > 1.0f))
		{
			s_bot.climbPhase = 1;
			s_bot.climbPhaseAt = now;
			s_bot.climbPressed = false;
		}
		if (s_bot.climbPhase == 3 && (Dist2D(pos, s_bot.climbStart) < 0.4f || now - s_bot.climbPhaseAt > 2.0f))
		{
			s_bot.climbPhase = 0;
			s_bot.climbPhaseAt = now;
		}
		Vec3 toStart = s_bot.climbStart - pos;
		toStart.z = 0.0f;
		s_ctl.moveDir = s_bot.climbPhase == 3 ? toStart.GetNormalizedSafe(s_bot.climbDir) : s_bot.climbPhase == 0 ? -s_bot.climbDir : s_bot.climbDir;
		s_ctl.sprint = s_bot.climbPhase == 1 && !s_bot.climbMode;
		// (up to the leader: still at the take-off, straight up in the air, and
		// on over the edge once the feet are about as high as it; in the air the
		// suit keeps 1.5 m/s of control at least)
		// (over a fence: on across once it is crossing, coming down too)
		if (s_bot.climbMode && (s_bot.climbPhase == 1 || (s_bot.climbPhase == 2 && pos.z < s_bot.climbFromZ + s_bot.climbRise - 0.5f))
			&& !(s_bot.climbOver && s_bot.climbPhase == 2 && overBy > 0.2f))
			s_ctl.moveDir.zero();
		// (past it: straight down, not on over what may be beyond)
		if (s_bot.climbOver && overBy >= s_bot.climbOverDist)
			s_ctl.moveDir.zero();
		// (facing it all the time: no slower backwards, the run straight in)
		s_ctl.look = true;
		s_ctl.yaw = Yaw(s_bot.climbDir);
		s_ctl.pitch = 0.0f;
		s_ctl.turnRate = 8.0f;
		const Vec3 view = pMe->GetViewQuatFinal().GetColumn1();
		const bool facing = Vec3(view.x, view.y, 0.0f).GetNormalizedSafe(Vec3(0, 1, 0)).Dot(s_bot.climbDir) > 0.9f;
		// (at the foot: the feet going up the bank, at the place it began, or
		// long enough on the way back to it)
		// (over a fence, begun at a run: it slides on along it from where it began,
		// and stood there with no jump to the end, the review)
		const bool atFoot = s_bot.climbOver || pos.z > s_bot.climbFromZ + 0.2f || Dist2D(pos, s_bot.climbStart) < 0.5f || (now - s_bot.climbPhaseAt > 0.8f && !s_bot.climbMode);
		s_ctl.jump = s_bot.climbPhase == 1 && ready && facing && now - s_bot.climbPhaseAt > 0.15f && atFoot;
		if (s_ctl.jump)
			s_bot.climbPressed = true;
		return true;
	}

	// along the face of what is in the way ahead, the side nearer to where
	// it wants to go
	Vec3 AlongObstacle(CPlayer* pMe, const Vec3& pos, const Vec3& dir, const Vec3& toward)
	{
		IPhysicalEntity* pSkip = pMe->GetEntity()->GetPhysics();
		Vec3 n = -dir;
		ray_hit hit;
		if (gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 1.0f), dir * 2.0f, ent_static | ent_rigid | ent_sleeping_rigid,
			WALK_GEOM, &hit, 1, &pSkip, pSkip ? 1 : 0))
			n = hit.n;
		n.z = 0;
		n.NormalizeSafe(-dir);
		Vec3 along(n.y, -n.x, 0);
		if (along.Dot(toward) < 0.0f)
			along = -along;
		return along;
	}

	// in a doorway, or between two things close on both sides: toward the
	// middle of the gap (the body caught on a door's frame it went through
	// a hand's breadth off the middle)
	Vec3 Centered(CPlayer* pMe, const Vec3& pos, const Vec3& dir)
	{
		IPhysicalEntity* pSkip = pMe->GetEntity()->GetPhysics();
		const Vec3 right(dir.y, -dir.x, 0);
		const Vec3 at = pos + Vec3(0, 0, 1.0f);
		ray_hit hl, hr;
		const int ents = ent_static | ent_rigid | ent_sleeping_rigid;
		const bool l = gEnv->pPhysicalWorld->RayWorldIntersection(at, -right * 0.8f, ents, WALK_GEOM, &hl, 1, &pSkip, pSkip ? 1 : 0) > 0;
		const bool r = gEnv->pPhysicalWorld->RayWorldIntersection(at, right * 0.8f, ents, WALK_GEOM, &hr, 1, &pSkip, pSkip ? 1 : 0) > 0;
		float push = 0.0f;
		if (l && r)
			push = (hr.dist - hl.dist) * 0.5f * 0.6f;
		else if (l && hl.dist < 0.45f)
			push = 0.4f;
		else if (r && hr.dist < 0.45f)
			push = -0.4f;
		return push ? (dir + right * push).GetNormalizedSafe(dir) : dir;
	}

	// walk toward a point; true when there
	// on the way to an item it wants (no strength jumps at it: it jumped at
	// a window for a box); any other way, to a downed teammate say, may
	bool GoingToLoot(const Vec3& goal)
	{
		IEntity* pLoot = s_bot.loot ? gEnv->pEntitySystem->GetEntity(s_bot.loot) : 0;
		return pLoot && Dist2D(goal, pLoot->GetWorldPos()) < 1.5f;
	}

	// (on the way to a downed teammate, to below the edge of what the one it follows
	// stands on: over a fence too; nobody is put next to him on those ways, the gate
	// would keep it from him for good, the review)
	bool s_mayVault = false;

	bool MoveTo(CPlayer* pMe, const Vec3& to, float stopAt, bool mayRun, bool mayCatchUp, const char* toName)
	{
		const Vec3 pos = pMe->GetEntity()->GetWorldPos();
		const float now = Now();
		Vec3 d = to - pos;
		d.z = 0;
		const float dist = d.GetLength();
		// the one it follows out of a straight walk for long and it gets no
		// nearer (a way round would): put next to him, however near he is.
		// After the dome's cutscene the host stood 5-7 m off outside the
		// door it stood behind; its own squares found no way out, the host's
		// navigation none indoors, and the catch-ups below wanted him > 8 m
		// off: it went to and fro at the wall for minutes (the user's game,
		// 2026-10-22). Not in a fight (going round there is on purpose)
		if (mayCatchUp && now >= s_bot.unreachCheckAt)
		{
			s_bot.unreachCheckAt = now + 0.5f;
			const bool inFightNow = now - s_bot.hitAt < 5.0f || (s_bot.enemy && now - s_bot.enemySeenAt < 3.0f);
			const bool clear = dist < 3.5f || fabsf(to.z - pos.z) > 3.0f || ClearWay(pMe, pos, to);
			if (clear || inFightNow || pMe->GetLinkedVehicle())
				s_bot.unreachSince = -1.0f;
			else if (s_bot.unreachSince < 0.0f || dist < s_bot.unreachBest - 1.5f)
			{
				// (out of reach from now, or nearer by a good step: round by a door)
				s_bot.unreachSince = now;
				s_bot.unreachBest = dist;
			}
			else if (now - s_bot.unreachSince > 20.0f)
			{
				Event("%s %.0f m off with something between for %.0f s, no nearer: put next to him", toName && *toName ? toName : "the one it follows",
					dist, now - s_bot.unreachSince);
				Ask(1, toName);
				s_bot.unreachSince = -1.0f;
			}
		}
		else if (!mayCatchUp)
			s_bot.unreachSince = -1.0f;
		// next to the one it follows with a wall between (he inside a hut,
		// it outside by the wall): not there yet, round by the door (for a
		// while: clutter may keep it from a straight walk to him for good)
		// (not in the middle of a climb: it stopped pressing on in the air)
		bool reached = dist <= stopAt && s_bot.climbUntil <= 0.0f;
		// (the one it follows up on a bank, a ledge over it: not there yet, for
		// a while. 4 m below the host it stopped in the middle of a jump up to
		// him, the distance being the one on the map; the user's game,
		// 2026-10-23. Not for ever: under a tower, a roof he is on, it stands
		// as before; not in a fight, it keeps its room there)
		const bool apart = mayCatchUp && to.z - pos.z > 2.0f && !s_bot.enemy && !pMe->GetLinkedVehicle();
		if (reached && mayCatchUp && ((dist > 1.5f && !ClearWay(pMe, pos, to)) || apart))
		{
			if (s_bot.arriveBlockedSince < 0.0f)
				s_bot.arriveBlockedSince = now;
			reached = now - s_bot.arriveBlockedSince > (apart ? 20.0f : 10.0f);
		}
		else
			s_bot.arriveBlockedSince = -1.0f;
		if (reached)
		{
			if (OnTrail(to))
				s_walk.trailUntil = -100.0f;
			s_walk.running = false;
			s_ctl.moveDir.zero();
			s_bot.stuck = 0;
			s_bot.progAt = now;
			s_bot.slideUntil = 0.0f;
			s_bot.pressTries = 0;
			s_bot.pressLeft = 1e9f;
			s_bot.farSince = -1;
			return true;
		}
		// how it gets on: the least way left so far, and when it got there.
		// Walking along a fence with the head against it is moving, not
		// getting anywhere
		if (Dist2D(s_bot.progGoal, to) > 2.0f || now - s_bot.progSeen > 1.5f)
		{
			s_bot.progGoal = to;
			s_bot.progBest = 1e9f;
			s_bot.progAt = now;
			s_bot.stuck = 0;
			s_bot.slideUntil = 0.0f;
			s_bot.pressTries = 0;
			s_bot.pressLeft = 1e9f;
		}
		s_bot.progSeen = now;
		// around what is in the way, by the host's navigation (straight
		// there looked at a few times a second)
		if (now >= s_bot.toCheckAt || Dist2D(s_bot.toCheckFor, to) > 0.5f)
		{
			s_bot.toCheckAt = now + 0.2f;
			s_bot.toCheckFor = to;
			s_bot.toClear = ClearWay(pMe, pos, to);
		}
		const bool blocked = s_bot.stuck > 0 || !s_bot.toClear;
		PinnedStep(pMe, pos, to, dist, mayCatchUp, toName);
		const Vec3 next = Waypoint(pMe, pos, to, dist, blocked);
		if (s_bot.progPath != s_bot.pathAt)
		{
			// a new way: measured along that one from now on (a way round
			// is longer than the straight line it could not walk)
			s_bot.progPath = s_bot.pathAt;
			s_bot.progBest = 1e9f;
		}
		// the point it goes to next not in a straight walk (a fence post,
		// a bin, a truck the host's navigation leaves out), or getting
		// nowhere: the way round close by, found on its own (again when
		// that point moves, now and then, and when it still gets nowhere)
		if (now >= s_bot.nextCheckAt || Dist2D(s_bot.nextCheckFor, next) > 0.5f)
		{
			s_bot.nextCheckAt = now + 0.2f;
			s_bot.nextCheckFor = next;
			s_bot.nextClear = ClearWay(pMe, pos, next);
		}
		const float toNext = Dist2D(pos, next);
		std::vector<Vec3>& local = s_bot.local;
		// close to the goal: the whole way there on its own (the host's way
		// may lead right through what it does not know: under a truck). Not
		// when the host's way goes round (by a door): its own squares, made
		// to go straight to the goal, found none through the wall and led it
		// into the wall nearest to him (the user's game of 2026-10-17: 20-30
		// s inside the bridge house by the door the host's way went out of)
		const bool hostWay = !s_bot.path.empty() && ((now - s_bot.pathAt < 12.0f && Dist2D(s_bot.pathGoal, to) < 4.0f) || OnTrail(to));
		const bool navDetour = hostWay && WayLeft(pos, to) > 1.3f * dist + 1.0f;
		const Vec3 target = dist < 14.0f && !navDetour ? to : next;
		const float toTarget = Dist2D(pos, target);
		if (!hostWay || Dist2D(s_bot.doorFor, to) > 4.0f)
			s_bot.doorMode = false;
		if ((!s_bot.nextClear && toNext < 16.0f) || s_bot.stuck > 0)
		{
			const bool moved = Dist2D(s_bot.localFor, target) > 1.5f || s_bot.localStage != s_bot.stuck;
			if (moved || now - s_bot.localAt > 3.0f)
			{
				int looked = 0;
				bool found = false;
				const float t0 = gEnv->pTimer->GetAsyncCurTime();
				GridBegin(pMe, pos, std::min(16.0f, std::max(toTarget, toNext) + 6.0f));
				if (!GridPath(pos, target, local, &looked, &found))
					local.clear();
				// not there within the squares (the way round is longer): to
				// the host's way's next point then
				if (!found && Dist2D(target, next) > 0.5f)
				{
					std::vector<Vec3> alt;
					int more = 0;
					bool there = false;
					if (GridPath(pos, next, alt, &more, &there) && there)
					{
						local.swap(alt);
						found = true;
					}
					looked += more;
				}
				string why = found ? string() : GridWhyAround(pos);
				// not found: once more on quarter-metre squares close by (a
				// narrow door, a gap between crates)
				float cell = GRID_CELL;
				if (!found && toTarget < 6.0f && now - s_bot.fineGridAt > 3.0f)
				{
					s_bot.fineGridAt = now;
					std::vector<Vec3> fine;
					int more = 0;
					bool there = false;
					GridBegin(pMe, pos, 6.0f, 0.25f);
					if (GridPath(pos, target, fine, &more, &there) && there)
					{
						local.swap(fine);
						found = true;
						cell = 0.25f;
					}
					looked += more;
				}
				s_bot.localFound = found;
				if (!found)
					s_bot.noWayAt = now;
				// (its own squares found no way to the goal itself: the host's
				// long way round is taken for it then, see Waypoint)
				if (!found && Dist2D(target, to) < 0.5f)
				{
					s_bot.ownNoneFor = to;
					s_bot.ownNoneAt = now;
				}
				else if (found && Dist2D(target, to) < 0.5f)
				{
					// (its own way to the goal: not the host's long way round)
					s_bot.ownNoneAt = -100.0f;
					s_bot.longWayAt = -100.0f;
				}
				if (found)
					s_bot.doorMode = false;
				// only nearer, not there: not walked into the wall between
				// (the square nearest to the goal is that wall's face). Along
				// the host's way point by point instead; with none, it waits
				// for one a moment (its own squares' best when the host's
				// navigation has no way either)
				const char* plan = found ? "found" : local.empty() ? "none" : "partial";
				if (!found && hostWay)
				{
					local.clear();
					if (!s_bot.doorMode || Dist2D(s_bot.doorFor, to) > 4.0f)
						Event("its own squares find no way to %s (%d looked at): along the host's navigation (%d points)", toName && *toName ? toName : "where it goes",
							looked, (int)s_bot.path.size());
					s_bot.doorMode = true;
					s_bot.doorFor = to;
				}
				else if (!found && !(now - s_bot.pathNoneAt < 10.0f && Dist2D(s_bot.pathNoneGoal, to) < 4.0f))
				{
					AskPath(to);
					// (waits only for the answer to an ask for this goal, 2 s at
					// most after it: not again with each plan while the one it
					// follows walks on)
					// (once for a goal: then its own squares' best, as before; it
					// stood by the hut's door, asking and waiting again every 3 s)
					const float askedAt = s_bot.pathAskAt - 3.0f;
					const bool waitedHere = Dist2D(s_bot.waitedFor, to) < 4.0f && now - s_bot.waitedAt < 15.0f;
					if (now - askedAt < 2.0f && s_bot.pathAt < askedAt && Dist2D(s_bot.pathAskGoal, to) < 4.0f && (!waitedHere || now < s_bot.waitWayUntil))
					{
						local.clear();
						s_bot.waitWayUntil = askedAt + 2.0f;
						if (!waitedHere)
						{
							s_bot.waitedFor = to;
							s_bot.waitedAt = now;
						}
					}
				}
				if (moved)
				{
					++s_bot.localPlans;
					CryLogAlways("[CoopAgent] a way round to %s close by: %s%s (%d squares looked at, %.1f ms, %.2f m squares%s%s%s)", toName && *toName ? toName : "where it goes",
						local.empty() ? "none" : string().Format("%d corners, %.1f m to the point %.1f m away", (int)local.size(),
							WayLeftOf(pos, local), toTarget).c_str(), local.empty() ? "" : string().Format(", %s", plan).c_str(), looked,
						(gEnv->pTimer->GetAsyncCurTime() - t0) * 1000.0f, cell, why.empty() ? "" : "; blocked round it: ", why.c_str(),
						s_gridSlopeRefused ? string().Format("; %d steps up a slope too steep", s_gridSlopeRefused).c_str() : "");
				}
				s_bot.localFor = target;
				s_bot.localAt = now;
				s_bot.localStage = s_bot.stuck;
				s_bot.progBest = 1e9f;
			}
			while (local.size() > 1 && Dist2D(local[0], pos) < 0.6f)
				local.erase(local.begin());
		}
		else
			local.clear();
		const float tail = Dist2D(target, to) < 0.01f ? 0.0f : WayLeft(target, to);
		const float left = local.empty() ? WayLeft(pos, to) : WayLeftOf(pos, local) + Dist2D(local.back(), target) + tail;
		s_bot.moveLeft = left;
		s_bot.moveLeftFor = to;
		s_bot.moveLeftAt = now;
		s_walk.moveFrame = s_walk.frame;
		s_walk.moveBeyond = left - stopAt;
		if (left < s_bot.progBest - 0.5f)
		{
			// (nearer only in the air, on a jump onto a ledge it fell back
			// from: not counted)
			const bool jumping = s_bot.climbUntil > 0.0f || (now - s_bot.jumpAt < 2.0f && Dist2D(pos, s_bot.sjPlace) < 3.0f && s_bot.sjTries >= 2);
			// (back from a step aside to where it pressed on is no gain: the looks began
			// again each time, and the one it follows never had it put next to him, the
			// review)
			if (s_bot.progBest < 1e8f && !jumping && left < s_bot.pressLeft - 0.5f)
			{
				s_bot.progAt = now;
				s_bot.stuck = 0;
				s_bot.pressTries = 0;
				s_bot.pressLeft = 1e9f;
			}
			s_bot.progBest = left;
		}
		Vec3 dn = (local.empty() ? next : local[0]) - pos;
		const float rise = (local.empty() ? next.z : local[0].z) - pos.z;
		// (the goal itself is no floor to jump onto: an item on a table, the
		// one it follows on a rock)
		const bool stepIsGoal = Dist2D(local.empty() ? next : local[0], to) < 0.3f;
		dn.z = 0;
		Vec3 dir = dn.GetLength() > 0.1f ? dn.GetNormalized() : d / dist;
		// up onto what the way goes on (a container's floor, a step too high
		// to walk): a jump right before it, not only when it got nowhere
		if (rise > 0.45f && rise < 1.3f && dn.GetLength() < 1.2f && now - s_bot.jumpAt > 1.5f && !stepIsGoal && s_bot.climbUntil <= 0.0f)
		{
			s_ctl.jump = true;
			s_bot.jumpAt = now;
		}
		// a bank or a ledge right ahead toward where it goes, that much higher
		// and no straight walk there: up it, as a player does (twice here at
		// most, then the way round; at the bank by the bridge the way round
		// was 50 m for the 9 m up to the host). (Not "a short way round found"
		// first: its squares' ways round along the bank led nowhere, it went
		// to and fro 60 m without a jump, a test of 2026-10-23)
		if (!s_bot.toClear && s_bot.climbUntil <= 0.0f && to.z - pos.z > 1.0f && dist > 0.5f && dist < 15.0f && now >= s_bot.climbLookAt
			&& now - s_bot.hitAt > 6.0f && !s_bot.retreating && !(s_bot.enemy && now - s_bot.enemySeenAt < 8.0f) && !GoingToLoot(to))
		{
			s_bot.climbLookAt = now + 0.5f;
			// (not to one under a roof: the floor of a room behind a house's
			// wall looks a ledge; that way is the door, the review)
			ray_hit roof;
			const bool indoors = gEnv->pPhysicalWorld->RayWorldIntersection(to + Vec3(0, 0, 2.0f), Vec3(0, 0, 6.0f), ent_static, WALK_GEOM, &roof, 1) > 0;
			bool terrain = false;
			const float ledge = indoors ? 0.0f : LedgeAhead(pMe, pos, d / dist, &terrain);
			if (ledge > 0.0f)
				StartClimb(pMe, pos, d / dist, ledge, "a bank up to where it goes", terrain);
		}
		// a fence, a closed gate right ahead with the one it follows beyond and no
		// way found: over it with a strength jump, as a player does. Every climb
		// above is for getting UP onto something, and it pressed 20 s against the
		// harbour's closed gate (2.9 m, 15 cm thick) the host had jumped over, until
		// it was put next to him (the user's game of 2026-10-26). Not while the
		// host's way goes round by a door, unless that gets it nowhere
		if ((mayCatchUp || s_mayVault) && !s_bot.toClear && s_bot.climbUntil <= 0.0f && now >= s_bot.fenceLookAt && (now - s_bot.noWayAt < 4.0f || s_bot.stuck > 0)
			&& (!navDetour || s_bot.stuck > 0) && dist > 0.5f && dist < 60.0f && now - s_bot.hitAt > 6.0f && !s_bot.retreating && !(s_bot.enemy && now - s_bot.enemySeenAt < 8.0f) && !GoingToLoot(to))
		{
			// (a timer of its own: the bank's look above spends its own every time, and
			// to one higher up beyond a gate this one never came, the review)
			s_bot.fenceLookAt = now + 0.25f;
			const Vec3 ahead[2] = { d / dist, dir };
			for (int k = 0; k < 2; ++k)
			{
				float height = 0.0f, thick = 0.0f, faceDist = 0.0f;
				Vec3 across(ZERO), face(ZERO);
				if (!FenceAhead(pMe, pos, ahead[k], height, thick, faceDist, across, face) || (to - face).Dot(across) <= 0.5f)
					continue;
				s_bot.fenceLookAt = now + 0.5f;
				// (right at it: an air's control of 1.65 m/s does not cross a metre more)
				const bool failedHere = Dist2D(pos, s_bot.climbPlace) < 3.0f && now - s_bot.climbPlaceAt < 60.0f && s_bot.climbFails > 0;
				if (faceDist < 0.9f && StartClimb(pMe, pos, across, height, "over what is in the way", false, 3.3f, 1))
				{
					s_bot.climbOver = true;
					s_bot.climbOverDist = faceDist + thick + 0.35f;
					// (the catch-up waits for it, not when it fell back here already)
					if (!failedHere)
					{
						s_bot.unreachSince = -1.0f;
						s_bot.progAt = now;
					}
				}
				break;
			}
		}
		// no nearer for a while: a fresh way from where it stands and a few
		// steps along what is in the way (first to the side the way goes,
		// then to the other, longer each time); a jump only onto something
		// low. Long without getting anywhere, the one it follows: put next
		// to him (never so to a downed teammate: it walks)
		static const float s_stages[] = { 3.0f, 7.0f, 12.0f, 18.0f, 25.0f, 33.0f, 42.0f, 52.0f };
		const float stalled = now - s_bot.progAt;
		if (s_bot.stuck < 8 && stalled > s_stages[s_bot.stuck])
		{
			// (on the same place as at the last look: what holds it is under everything it
			// looks with, the way free to all of it)
			const bool pressed = s_bot.stuck >= 1 && Dist2D(pos, s_bot.stageAt) < 0.3f && s_bot.climbUntil <= 0.0f;
			s_bot.stageAt = pos;
			++s_bot.stuck;
			++s_bot.stuckTimes;
			s_bot.pathAt = -100.0f;    // the way it had led nowhere: a new one
			s_bot.pathAskAt = 0.0f;
			AskPath(to);
			Vec3 along = AlongObstacle(pMe, pos, dir, dn.GetLength() > 0.1f ? dn : d);
			if (!(s_bot.stuck & 1))
				along = -along;
			s_bot.slideDir = along;
			s_bot.slideUntil = now + 1.0f + 0.5f * (float)s_bot.stuck;
			s_bot.slidePressed = false;
			const bool low = LowObstacleAhead(pMe, pos, dir);
			if (low)
				s_ctl.jump = true;
			// too high to jump onto as it is (a container's floor, a crate):
			// a strength jump (the suit's mode first: SuitStep)
			// (not for an item on the ground: it jumped at a window for a box)
			else if (s_bot.strengthJumpAt < 0.0f && pMe->GetNanoSuit() && pMe->GetNanoSuit()->GetSuitEnergy() >= 90.0f && now - s_bot.hitAt > 6.0f
				&& !s_bot.retreating && !(s_bot.enemy && now - s_bot.enemySeenAt < 8.0f) && !GoingToLoot(to))
			{
				bool terrain = false;
				const float ledge = LedgeAhead(pMe, pos, dir, &terrain);
				// (twice at the same place and still there: not again. It jumped
				// at a 1.6 m ledge a dozen times on the way to the host, fell back
				// each time, the energy gone each time, and as each jump got it a
				// little nearer it never counted as stuck long enough to be put
				// next to him)
				// (a climb now: straight at it, no step along the face)
				if (ledge > 0.0f && rise > 0.3f && StartClimb(pMe, pos, dir, ledge, "something in the way it got no further at", terrain))
					s_bot.slideUntil = 0.0f;
			}
			Event("no nearer to %s for %.0f s (%.0f m to go): a new way, a way round close by%s", toName && *toName ? toName : "where it goes",
				stalled, dist, low ? ", a jump over something low" : "");
			// pressing on with a way "found": nothing above moves it (a step along what is
			// in the way only with no way, a jump only at something it sees, and a walk to a
			// downed teammate is never put next to him). It stood 40 s 8 m from the downed
			// host, pressing east on the line of the harbour's rails (run 261031-104416).
			// A jump, as a player does; the next time a step ahead to one side, then a jump,
			// then the other side
			if (pressed && !low && s_bot.climbUntil <= 0.0f)
			{
				++s_bot.pressTries;
				s_bot.pressLeft = left;
				if (!(s_bot.pressTries & 1))
				{
					const Vec3 base = (s_bot.stuck & 1) ? along : -along;
					const Vec3 side = (s_bot.pressTries & 2) ? base : -base;
					// (not over an edge, not into the water: a step leaves the plan, and the
					// plan's squares are what keeps off a roof's edge or a quay's)
					auto stepFree = [&](const Vec3& s) -> bool
					{
						const Vec3 at = pos + s * 1.5f;
						IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics();
						ray_hit ground;
						if (!gEnv->pPhysicalWorld->RayWorldIntersection(at + Vec3(0, 0, 1.0f), Vec3(0, 0, -1.7f), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
							WALK_GEOM, &ground, 1, &pSelf, pSelf ? 1 : 0))
							return false;
						const float water = gEnv->p3DEngine->GetWaterLevel(&ground.pt);
						return water <= WATER_LEVEL_UNKNOWN || water < ground.pt.z + 0.5f;
					};
					const Vec3 one = (dir + side).GetNormalizedSafe(side), other = (dir - side).GetNormalizedSafe(-side);
					if (stepFree(one) || stepFree(other))
					{
						s_bot.slideDir = stepFree(one) ? one : other;
						s_bot.slidePressed = true;
					}
				}
				const bool step = s_bot.slidePressed;
				if (!step)
				{
					s_ctl.jump = true;
					s_bot.jumpAt = now;
				}
				pe_status_living live;
				IPhysicalEntity* pLive = pMe->GetEntity()->GetPhysics();
				if (pLive && pLive->GetStatus(&live))
				{
					IEntity* pOn = live.pGroundCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(live.pGroundCollider) : 0;
					Event("presses on at %.1f %.1f %.1f, nothing in its way it sees: %s (asks %.1f m/s, moves %.1f; the ground's slope %.2f %.2f %.2f, on %s%s)", pos.x, pos.y, pos.z,
						step ? "a step aside" : "a jump", live.velRequested.GetLength(), live.vel.GetLength(), live.groundSlope.x, live.groundSlope.y, live.groundSlope.z,
						pOn ? pOn->GetName() : live.pGroundCollider ? "the level" : "nothing", live.bStuck ? ", stuck" : "");
				}
			}
		}
		// (close to him too, long without getting anywhere: inside a hut, it
		// outside by the wall, it pressed against that wall for good)
		if (s_bot.stuck >= 4 && mayCatchUp && (dist > 8.0f || s_bot.stuck >= 5))
			Ask(1, toName);
		// going round within 4 m for 15 s, no nearer to the one it follows:
		// put next to him. (The host's navigation led up a rock 4 m high over
		// 2 m, as the soldiers go; it went to and fro under it a minute, each
		// step a little nearer, so never stuck long enough by the count above)
		// (not in a fight: side steps there are going round on purpose)
		const bool inFight = now - s_bot.hitAt < 5.0f || (s_bot.enemy && now - s_bot.enemySeenAt < 3.0f);
		if (mayCatchUp && dist > 8.0f && !inFight)
		{
			if (s_bot.circleSince < 0.0f || now - s_bot.circleLast > 1.0f || Dist2D(pos, s_bot.circleAt) > 4.0f || dist < s_bot.circleBest - 2.0f)
			{
				s_bot.circleAt = pos;
				s_bot.circleSince = now;
				s_bot.circleBest = dist;
			}
			else if (now - s_bot.circleSince > 15.0f)
			{
				Event("going round within 4 m for %.0f s, %.0f m from %s: put next to him", now - s_bot.circleSince, dist, toName && *toName ? toName : "him");
				Ask(1, toName);
				s_bot.circleSince = -1.0f;
			}
			s_bot.circleLast = now;
		}
		else
			s_bot.circleSince = -1.0f;
		if (now < s_bot.slideUntil && (local.empty() || s_bot.slidePressed))
		{
			// past its end: the way to the point is free again
			// (a step from where it pressed on: a little way off that place is all it is for)
			if (s_bot.slidePressed ? Dist2D(pos, s_bot.stageAt) > 1.2f : ClearWay(pMe, pos, next))
			{
				s_bot.slideUntil = 0.0f;
				s_bot.slidePressed = false;
			}
			else
				dir = s_bot.slideDir;
		}
		// far behind for a while: put next to the one it follows
		if (mayCatchUp && dist > 60.0f)
		{
			if (s_bot.farSince < 0)
				s_bot.farSince = now;
			else if (now - s_bot.farSince > 4.0f)
			{
				Ask(1, toName);
				s_bot.farSince = -1;
			}
		}
		else
			s_bot.farSince = -1;
		// the way round close by goes between what is there: no steering
		// off it (that took it back against the fence). Along the host's way
		// through a door: none either, the middle of the doorway; straight on
		// to a point in a free walk close by neither (a stair looked like a
		// wall ahead). Waiting for the host's way: still
		if (local.empty() && !hostWay && now < s_bot.waitWayUntil)
			s_ctl.moveDir.zero();
		else if (s_bot.doorMode && local.empty())
			s_ctl.moveDir = Centered(pMe, pos, dir);
		else if (local.empty() && !(s_bot.nextClear && toNext < 6.0f))
			s_ctl.moveDir = Steer(pMe, pos, dir);
		else
			s_ctl.moveDir = local.empty() ? dir : Dist2D(local[0], pos) < 1.5f ? Centered(pMe, pos, dir) : dir;
		if (OldMove())
			s_ctl.sprint = mayRun && dist > 15.0f;
		else
		{
			// runs as a player does by the way left (round a rock, along a way),
			// on from 12 m, off under 6; not in a climb, a doorway, round a corner of
			// its own way close by, toward an edge or water a little ahead
			if (Dist2D(s_walk.runFor, to) > 4.0f)
				s_walk.running = false;
			s_walk.runFor = to;
			s_walk.snapOk = !s_bot.doorMode && (local.empty() || Dist2D(local[0], pos) > 2.5f);
			bool ground = true;
			if (mayRun && s_walk.snapOk && left > 6.0f)
			{
				const Vec3 ahead = pos + s_ctl.moveDir.GetNormalizedSafe(dir) * 3.0f;
				ray_hit hit;
				IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics();
				ground = gEnv->pPhysicalWorld->RayWorldIntersection(ahead + Vec3(0, 0, 1.5f), Vec3(0, 0, -3.5f), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
					WALK_GEOM, &hit, 1, &pSelf, pSelf ? 1 : 0) > 0;
				if (ground)
				{
					const float water = gEnv->p3DEngine->GetWaterLevel(&hit.pt);
					ground = water <= WATER_LEVEL_UNKNOWN || water < hit.pt.z + 0.5f;
				}
			}
			s_walk.running = mayRun && s_bot.climbUntil <= 0.0f && s_walk.snapOk && ground && left > (s_walk.running ? 6.0f : 12.0f);
			s_ctl.sprint = s_walk.running;
		}
		ClimbStep(pMe, pos);
		return false;
	}

	void LookAt(const Vec3& eye, const Vec3& at, float rate)
	{
		const Vec3 d = at - eye;
		s_ctl.look = true;
		s_ctl.lookAim = false;
		s_ctl.yaw = Yaw(d);
		s_ctl.pitch = Pitch(d);
		s_ctl.turnRate = rate;
	}

	// facing the way it walks, as a player walks: on every walk where nothing
	// else has the view (to the LAW's place, to a thing, to the leader's vehicle
	// it walked with the view left where it was, sideways and backwards; the
	// user's game of 2026-11-02), and on a walk of more than 8 m with an enemy
	// picked it has not seen for a moment (it aimed at him through the hill).
	// A climb has the view (it faces what it climbs, steps back for a run)
	void FaceStep(CPlayer* pMe)
	{
		if (OldMove() || !pMe || s_ctl.moveDir.GetLengthSquared() < 0.01f || s_bot.climbUntil > 0.0f || pMe->GetLinkedVehicle())
			return;
		const bool aimStale = s_ctl.lookAim && Now() - s_walk.aimSeenAt > 1.5f && s_walk.moveFrame == s_walk.frame && s_walk.moveBeyond > 8.0f;
		if (s_ctl.look && !aimStale)
			return;
		s_walk.facedFrame = s_walk.frame;
		s_ctl.look = true;
		s_ctl.lookAim = false;
		s_ctl.yaw = Yaw(s_ctl.moveDir);
		s_ctl.pitch = 0.0f;
		s_ctl.turnRate = 5.0f;
	}

	// the leader's trail: where he walked, as its own game has him, a point a
	// metre (a teleport, a ride: a new trail). His body is its last point
	void TrailStep(IActor* pLeader)
	{
		if (OldMove() || !pLeader)
			return;
		std::vector<Vec3>& t = s_walk.trail;
		if (pLeader->GetEntityId() != s_walk.trailOf)
		{
			t.clear();
			s_walk.trailOf = pLeader->GetEntityId();
		}
		if (pLeader->GetLinkedVehicle())
			return;
		const Vec3 p = pLeader->GetEntity()->GetWorldPos();
		// (a copy put somewhere strange: deep under the terrain, high over it)
		const float ground = gEnv->p3DEngine->GetTerrainElevation(p.x, p.y);
		if (p.z < ground - 40.0f || p.z > ground + 60.0f)
			return;
		// (in the air - a jump down a roof, a cliff - no walk; swimming none
		// either: a trail with a gap there starts afresh)
		pe_status_living live;
		IPhysicalEntity* pPhys = pLeader->GetEntity()->GetPhysics();
		if (pPhys && pPhys->GetStatus(&live) && live.bFlying)
			return;
		const float water = gEnv->p3DEngine->GetWaterLevel(&p);
		if (water > WATER_LEVEL_UNKNOWN && water > p.z + 0.6f)
		{
			t.clear();
			return;
		}
		if (!t.empty())
		{
			if (t.back().GetDistance(p) > 8.0f || t.back().z - p.z > 1.5f)
				t.clear();
			else if (Dist2D(t.back(), p) < 1.0f && fabsf(t.back().z - p.z) < 0.7f)
				return;
		}
		t.push_back(p);
		if (t.size() > 600)
			t.erase(t.begin(), t.begin() + 100);
	}

	// ------------------------------------------------------------------
	// things to carry (the agent's "grab", "throw", "drop"): the left hand as
	// a player's (CoopProps makes every game see it the same)
	enum ECarry { eC_None, eC_Grab, eC_Carry, eC_Throw, eC_Drop, eC_Thrown };
	struct SCarry
	{
		EntityId prop;
		int mode;
		float since, pressAt;
		Vec3 at;            // where to throw it (zero: where it looks)
		string name;
		SCarry(): prop(0), mode(eC_None), since(0), pressAt(0), at(ZERO) {}
	} s_carry;

	COffHand* OffHand(CPlayer* pMe)
	{
		return pMe ? static_cast<COffHand*>(pMe->GetWeaponByClass(CItem::sOffHandClass)) : 0;
	}

	Vec3 Middle(IEntity* pEntity)
	{
		AABB box;
		pEntity->GetWorldBounds(box);
		return box.IsEmpty() ? pEntity->GetWorldPos() : box.GetCenter();
	}

	// one the left hand takes (Properties.bPickable, as COffHand asks: most
	// loose things of a level are not, the wheels of a trash container too)
	bool Pickable(IEntity* pEntity)
	{
		IScriptTable* pScript = pEntity->GetScriptTable();
		SmartScriptTable props;
		int pickable = 1;
		return !(pScript && pScript->GetValue("Properties", props) && props->GetValue("bPickable", pickable) && !pickable);
	}

	// a thing by its name, its id, or "nearest" (within 8 m)
	IEntity* FindThing(CPlayer* pMe, const string& what)
	{
		if (what.empty() || what == "nearest")
		{
			const Vec3 pos = pMe->GetEntity()->GetWorldPos();
			IPhysicalEntity** list = 0;
			const int n = gEnv->pPhysicalWorld->GetEntitiesInBox(pos - Vec3(8, 8, 4), pos + Vec3(8, 8, 4), list, ent_rigid | ent_sleeping_rigid);
			IEntity* pBest = 0;
			float best = 1e9f;
			for (int i = 0; i < n; ++i)
			{
				IEntity* pEntity = gEnv->pEntitySystem->GetEntityFromPhysics(list[i]);
				if (!pEntity || !CoopProps::Eligible(pEntity) || !Pickable(pEntity) || CoopProps::IsHeld(pEntity->GetId()))
					continue;
				const float d = Middle(pEntity).GetDistance(pos);
				if (d < best)
				{
					best = d;
					pBest = pEntity;
				}
			}
			return pBest;
		}
		const int id = atoi(what.c_str());
		if (id > 0 && what.find_first_not_of("0123456789") == string::npos)
			return gEnv->pEntitySystem->GetEntity((EntityId)id);
		return gEnv->pEntitySystem->FindEntityByName(what.c_str());
	}

	// a step of an order with a thing: true while it takes the frame (walks
	// to it, aims, presses the key)
	bool CarryStep(CPlayer* pMe, const Vec3& pos, const Vec3& eye, bool busy)
	{
		if (s_carry.mode == eC_None)
			return false;
		COffHand* pOffHand = OffHand(pMe);
		const EntityId held = pOffHand ? pOffHand->CoopHeldId() : 0;
		IEntity* pThing = gEnv->pEntitySystem->GetEntity(s_carry.prop);
		const float now = Now();
		switch (s_carry.mode)
		{
		case eC_Grab:
		{
			if (!pThing)
			{
				Event("the thing to pick up is gone");
				s_carry = SCarry();
				return false;
			}
			if (held == s_carry.prop && pOffHand->CoopHolding())
			{
				Event("holds %s", s_carry.name.c_str());
				s_carry.mode = eC_Carry;
				return false;
			}
			if (now - s_carry.since > 25.0f)
			{
				Event("could not pick up %s", s_carry.name.c_str());
				s_carry = SCarry();
				return false;
			}
			// (somebody else picked it up meanwhile)
			if (CoopProps::IsHeld(s_carry.prop) && held != s_carry.prop)
			{
				Event("%s is in somebody else's hands", s_carry.name.c_str());
				s_carry = SCarry();
				return false;
			}
			// (a teammate down, or shot at: that first)
			if (busy)
				return false;
			Fire(pMe, false);
			HoldUse(pMe, false, 0);
			const Vec3 middle = Middle(pThing);
			const float d = Dist2D(middle, pos);
			if (d > 1.3f)
			{
				MoveTo(pMe, middle, 1.2f, d > 5.0f, false, s_carry.name.c_str());
				// (at it close by or in a straight walk; else along its way, FaceStep)
				if (OldMove() || (s_bot.climbUntil <= 0.0f && (d < 6.0f || s_bot.toClear)))
					LookAt(eye, middle, 6.0f);
			}
			else
			{
				LookAt(eye, middle, 8.0f);
				// (aimed at it: the use key, as a player)
				const Vec3 view = pMe->GetViewQuatFinal().GetColumn1();
				const Vec3 to = (middle - eye).GetNormalizedSafe(view);
				if (view.Dot(to) > 0.985f && now >= s_carry.pressAt && pOffHand && pOffHand->GetOffHandState() == eOHS_INIT_STATE)
				{
					Press(pMe, g_pGame->Actions().use, true);
					Press(pMe, g_pGame->Actions().use, false);
					s_carry.pressAt = now + 1.5f;
					Event("reaches for %s (%.1f m)", s_carry.name.c_str(), middle.GetDistance(eye));
				}
			}
			s_bot.doing.Format("picking up %s", s_carry.name.c_str());
			return true;
		}
		case eC_Carry:
			if (held != s_carry.prop)
			{
				Event("no longer holds %s", s_carry.name.c_str());
				s_carry = SCarry();
			}
			return false;
		case eC_Throw:
		case eC_Drop:
		{
			if (held != s_carry.prop || !held)
			{
				s_carry = SCarry();
				return false;
			}
			Fire(pMe, false);
			HoldUse(pMe, false, 0);
			// (not in the middle of a swing)
			if (!pOffHand->CoopHolding())
				return true;
			if (!s_carry.at.IsZero())
				LookAt(eye, s_carry.at, 8.0f);
			// (a moment to turn to where it throws)
			if (now - s_carry.since < (s_carry.at.IsZero() ? 0.1f : 0.6f))
				return true;
			const bool drop = s_carry.mode == eC_Drop;
			const ActionId& key = drop ? g_pGame->Actions().zoom : g_pGame->Actions().use;
			Press(pMe, key, true);
			Press(pMe, key, false);
			Event("%s %s", drop ? "drops" : "throws", s_carry.name.c_str());
			if (drop)
			{
				s_carry = SCarry();
				return true;
			}
			s_carry.mode = eC_Thrown;
			s_carry.since = now;
			return true;
		}
		case eC_Thrown:
			// (the aim kept until it leaves the hand: the throw takes the eyes'
			// direction 0.15-0.4 s after the key)
			if (held == s_carry.prop && now - s_carry.since < 1.0f)
			{
				if (!s_carry.at.IsZero())
					LookAt(eye, s_carry.at, 8.0f);
				return true;
			}
			s_carry = SCarry();
			return false;
		}
		return false;
	}

	// ------------------------------------------------------------------
	// weapons: the best one with ammo in the hands; more from the ground

	// how good a weapon is to fight with (0: not one: fists, rockets,
	// explosives, tools)
	int WeaponRank(const char* cls)
	{
		static const struct { const char* name; int rank; } s_ranks[] = {
			{ "SCAR", 9 }, { "FY71", 9 }, { "GaussRifle", 8 }, { "SMG", 8 }, { "Shotgun", 7 }, { "Hurricane", 7 },
			{ "MOAC", 7 }, { "MOAR", 6 }, { "DSG1", 6 }, { "SOCOM", 3 },
		};
		for (size_t i = 0; i < sizeof(s_ranks) / sizeof(s_ranks[0]); ++i)
			if (!stricmp(cls, s_ranks[i].name))
				return s_ranks[i].rank;
		return 0;
	}

	// shots it has for a weapon: the clip and what it carries for it
	int WeaponShots(CPlayer* pMe, IItem* pItem)
	{
		IWeapon* pWeapon = pItem ? pItem->GetIWeapon() : 0;
		IFireMode* pMode = pWeapon ? pWeapon->GetFireMode(pWeapon->GetCurrentFireMode()) : 0;
		if (!pMode)
			return 0;
		int shots = pMode->GetAmmoCount();
		if (pMode->GetAmmoType() && pMe->GetInventory())
			shots += pMe->GetInventory()->GetAmmoCount(pMode->GetAmmoType());
		return shots;
	}

	// the best weapon it carries that can shoot (0 rank: none)
	IItem* BestWeapon(CPlayer* pMe, int* pRank = 0)
	{
		IInventory* pInventory = pMe->GetInventory();
		IItemSystem* pItems = g_pGame->GetIGameFramework()->GetIItemSystem();
		IItem* pBest = 0;
		int bestRank = 0, bestShots = 0;
		for (int i = 0; pInventory && i < pInventory->GetCount(); ++i)
		{
			IItem* pItem = pItems->GetItem(pInventory->GetItem(i));
			if (!pItem || !pItem->CanSelect())
				continue;
			const int rank = WeaponRank(pItem->GetEntity()->GetClass()->GetName());
			const int shots = rank ? WeaponShots(pMe, pItem) : 0;
			if (shots > 0 && (rank > bestRank || (rank == bestRank && shots > bestShots)))
			{
				pBest = pItem;
				bestRank = rank;
				bestShots = shots;
			}
		}
		if (pRank)
			*pRank = bestRank;
		return pBest;
	}

	// the best weapon in the hands (not in the middle of a reload)
	void ChooseWeapon(CPlayer* pMe, bool now)
	{
		// (not the LAW, the C4 or the detonator away while it uses them)
		if (s_heavy.phase != 0)
			return;
		if (!now && Now() < s_bot.weaponAt)
			return;
		s_bot.weaponAt = Now() + 1.0f;
		if (Now() < s_bot.reloadAt || Now() < s_bot.switchAt)
			return;
		// not swimming (the fists only there, as in single player: it took
		// out its rifle again and swam holding it out) nor in a vehicle's seat
		// (put away there; a rifle drawn as it got in stayed in its hands at
		// the boat's gun on the host's screen, the user's game of 2026-10-23)
		if (pMe->GetLinkedVehicle() || pMe->IsSwimming() || pMe->ShouldSwim())
			return;
		// not while the left hand picks something up: the weapon in the
		// right one would stay in the one-hand pose
		if (COffHand* pOffHand = static_cast<COffHand*>(pMe->GetWeaponByClass(CItem::sOffHandClass)))
			if (pOffHand->GetOffHandState() != eOHS_INIT_STATE)
				return;
		IItem* pCurrent = pMe->GetCurrentItem();
		const int currentRank = pCurrent ? WeaponRank(pCurrent->GetEntity()->GetClass()->GetName()) : 0;
		const int currentShots = currentRank ? WeaponShots(pMe, pCurrent) : 0;
		int bestRank = 0;
		IItem* pBest = BestWeapon(pMe, &bestRank);
		if (!pBest || pBest == pCurrent || (currentShots > 0 && currentRank >= bestRank))
			return;
		const char* cls = pBest->GetEntity()->GetClass()->GetName();
		Fire(pMe, false);
		pMe->SelectItemByName(cls, true);
		s_bot.switchAt = Now() + 1.5f;
		Event("takes the %s%s", cls, currentRank && !currentShots ? " (no ammo left for the other one)" : "");
	}

	bool LootGivenUp(EntityId id)
	{
		std::map<EntityId, float>::iterator it = s_bot.lootFailed.find(id);
		if (it == s_bot.lootFailed.end())
			return false;
		if (Now() - it->second < 60.0f)
			return true;
		s_bot.lootFailed.erase(it);
		return false;
	}

	// lying with no owner for a moment: what the server gives a player comes
	// to this game first as a weapon with no owner where he stands, his
	// pick-up of it a moment later. Right after the host's revive it went for
	// his new shotgun at his head, 1 m off, and its game crashed as the hand
	// came back (2026-11-04). Owned or hidden meanwhile: the count starts again
	bool LootSettled(EntityId id)
	{
		static const bool s_old = getenv("COOP_TEST_OLD_LOOT") != 0;
		if (s_old)
			return true;
		if (s_bot.lootSeen.size() > 512)
			s_bot.lootSeen.clear();
		const float now = Now();
		std::map<EntityId, float>::iterator it = s_bot.lootSeen.find(id);
		if (it == s_bot.lootSeen.end() || it->second > now)
		{
			s_bot.lootSeen[id] = now;
			return false;
		}
		return now - it->second >= 1.5f;
	}

	// this one, and what lies with it (the rest of a box's content behind
	// the same wall), left alone for a minute
	void GiveUpLoot(IEntity* pLoot, const char* why)
	{
		if (!pLoot)
			return;
		const Vec3 at = pLoot->GetWorldPos();
		SEntityProximityQuery query;
		query.box = AABB(at - Vec3(2.0f, 2.0f, 1.5f), at + Vec3(2.0f, 2.0f, 1.5f));
		gEnv->pEntitySystem->QueryProximity(query);
		int n = 0;
		for (int i = 0; i < query.nCount; ++i)
			if (query.pEntities[i] && g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(query.pEntities[i]->GetId()))
			{
				s_bot.lootFailed[query.pEntities[i]->GetId()] = Now();
				++n;
			}
		s_bot.lootFailed[pLoot->GetId()] = Now();
		if (why)
			Event("leaves the %s and %d more there: %s", pLoot->GetClass()->GetName(), max(0, n - 1), why);
	}

	// the one it follows under a follow/free order, alive (0: none)
	IActor* FollowedLeader()
	{
		if (s_bot.order != eO_Follow && s_bot.order != eO_Free)
			return 0;
		IActor* pLead = s_bot.leader.empty() ? HostPlayer() : ActorByName(s_bot.leader.c_str());
		return pLead && pLead->GetHealth() > 0 ? pLead : 0;
	}

	// a carried weapon that shoots the ammo in that box, and how much it has
	// for it (-1: none of its weapons does)
	int ShotsForAmmo(CPlayer* pMe, const char* ammo)
	{
		IInventory* pInventory = pMe->GetInventory();
		IItemSystem* pItems = g_pGame->GetIGameFramework()->GetIItemSystem();
		int best = -1;
		for (int i = 0; pInventory && ammo && *ammo && i < pInventory->GetCount(); ++i)
		{
			IItem* pItem = pItems->GetItem(pInventory->GetItem(i));
			IWeapon* pWeapon = pItem && pItem->CanSelect() && WeaponRank(pItem->GetEntity()->GetClass()->GetName()) ? pItem->GetIWeapon() : 0;
			IFireMode* pMode = pWeapon ? pWeapon->GetFireMode(pWeapon->GetCurrentFireMode()) : 0;
			if (pMode && pMode->GetAmmoType() && !stricmp(pMode->GetAmmoType()->GetName(), ammo))
				best = max(best, WeaponShots(pMe, pItem));
		}
		return best;
	}

	// the ammo in a box on the ground (its archetype's properties)
	string BoxAmmo(IEntity* pBox)
	{
		IScriptTable* pScript = pBox->GetScriptTable();
		SmartScriptTable props;
		const char* name = 0;
		if (pScript && pScript->GetValue("Properties", props) && props->GetValue("AmmoName", name) && name)
			return name;
		return "";
	}

	// a weapon or ammo on the ground worth going for: a better weapon than
	// it has, or ammo for one it has when it runs low
	IEntity* FindLoot(CPlayer* pMe, const Vec3& pos, float range)
	{
		int bestRank = 0;
		IItem* pBest = BestWeapon(pMe, &bestRank);
		const int shots = pBest ? WeaponShots(pMe, pBest) : 0;
		const bool low = !pBest || bestRank < 6 || shots < 60;
		// (following: nothing farther than 12 m from him, it would turn back
		// at 14 m and come again for it)
		IActor* pLead = pBest ? FollowedLeader() : 0;
		const Vec3 leadPos = pLead ? pLead->GetEntity()->GetWorldPos() : Vec3(ZERO);
		SEntityProximityQuery query;
		query.box = AABB(pos - Vec3(range, range, 4.0f), pos + Vec3(range, range, 4.0f));
		gEnv->pEntitySystem->QueryProximity(query);
		IItemSystem* pItems = g_pGame->GetIGameFramework()->GetIItemSystem();
		IInventory* pInventory = pMe->GetInventory();
		IEntity* pFound = 0;
		bool foundSettled = false;
		float foundDist = range;
		for (int i = 0; i < query.nCount; ++i)
		{
			IEntity* pEntity = query.pEntities[i];
			if (!pEntity || LootGivenUp(pEntity->GetId()))
				continue;
			IItem* pItem = pItems->GetItem(pEntity->GetId());
			if (!pItem || pItem->GetOwnerId() || pEntity->IsHidden())
			{
				if (pItem)
					s_bot.lootSeen.erase(pEntity->GetId());
				continue;
			}
			// (each one counted from when it is first seen so; the nearest one
			// not yet settled is waited for, not passed for one farther off)
			const bool settled = LootSettled(pEntity->GetId());
			const char* cls = pEntity->GetClass()->GetName();
			const int rank = WeaponRank(cls);
			const bool have = pInventory && pInventory->GetItemByClass(pEntity->GetClass()) != 0;
			const bool ammoBox = !stricmp(cls, "CustomAmmoPickup");
			// better than its own; or more ammo (the same weapon again, a
			// box) when it runs low
			if (!(rank > bestRank && !have) && !(low && ((have && rank) || ammoBox)))
				continue;
			if (pLead && Dist2D(pEntity->GetWorldPos(), leadPos) > 12.0f)
				continue;
			// (a box the server would not give it: full of that ammo, or none
			// of its weapons takes it. It never got one: 0 of 10, use pressed
			// 15 times at each)
			if (ammoBox && !static_cast<CAmmoPickup*>(pItem)->CheckAmmoRestrictions(pMe->GetEntityId()))
				continue;
			// (a box only with ammo for one of its weapons that runs low on it,
			// the empty rifle too: low on the SCAR's it took one FY71 box after
			// another in the hut, the SCAR as low; with a pistol full of
			// rounds it went from box to box)
			if (ammoBox)
			{
				const int forIt = ShotsForAmmo(pMe, BoxAmmo(pEntity).c_str());
				if (forIt < 0 || forIt >= 60)
					continue;
			}
			const float d = Dist2D(pEntity->GetWorldPos(), pos);
			if (d < foundDist && fabsf(pEntity->GetWorldPos().z - pos.z) < 3.0f)
			{
				// (one it sees from where it stands, not behind a wall: a box
				// inside the hut 4 m off through its wall, it strength-jumped at
				// the window 20 s, pressed against the wall)
				AABB box;
				pEntity->GetWorldBounds(box);
				const Vec3 at = box.IsEmpty() ? pEntity->GetWorldPos() : box.GetCenter();
				const Vec3 from = pos + Vec3(0, 0, 1.4f);
				IPhysicalEntity* skip[2] = { pMe->GetEntity()->GetPhysics(), pEntity->GetPhysics() };
				ray_hit wall;
				// (walls only: the ray to an item lying on rolling ground
				// grazed the ground and hid it; a railing, an invisible wall is
				// one to the feet, whatever the eyes see through it)
				if (FirstBlock(from, at - from, ent_static, skip, 2, wall, eT_Walk) && wall.dist < at.GetDistance(from) - 0.5f)
					continue;
				foundDist = d;
				pFound = pEntity;
				foundSettled = settled;
			}
		}
		return foundSettled ? pFound : 0;
	}

	// goes to what it found on the ground, looks at it, takes it (the use
	// key, as a player: the hand reaches for it); true while busy with it
	bool Loot(CPlayer* pMe, const Vec3& pos, const Vec3& eye, bool fighting)
	{
		if (s_heavy.phase != 0)
			return false;
		IEntity* pLoot = s_bot.loot ? gEnv->pEntitySystem->GetEntity(s_bot.loot) : 0;
		// (the LAW or C4 it goes to pick up for a vehicle to destroy: not
		// left for the one it follows walking on, nor given up so soon; but
		// not in a fight, nor 60 m from him)
		bool errand = s_bot.loot && s_bot.loot == s_heavy.fetch;
		if (errand)
		{
			IActor* pLead = FollowedLeader();
			const bool farOff = pLead && Dist2D(pLead->GetEntity()->GetWorldPos(), pos) > 60.0f;
			if (fighting || Now() - s_bot.hitAt < 3.0f || farOff)
			{
				Event("leaves the %s for now: %s", s_bot.lootClass.c_str(), farOff ? "too far from the one it follows" : "a fight on");
				// (no other one either for 20 s: by Harbor's warehouse it went for
				// a LAW, a C4, a LAW again between the soldiers coming out)
				s_bot.lootFailed[s_bot.loot] = Now() - 40.0f;
				s_fetchPauseUntil = Now() + 20.0f;
				s_bot.loot = 0;
				s_heavy.fetch = 0;
				return false;
			}
		}
		IItem* pItem = pLoot ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(pLoot->GetId()) : 0;
		if (s_bot.loot && (!pItem || pItem->GetOwnerId() || pLoot->IsHidden()))
		{
			// taken (by it, or by someone; an ammo box is gone from the
			// ground once taken: it went unlogged so)
			if (pItem && pItem->GetOwnerId() == pMe->GetEntityId())
				Event("picked up the %s", pLoot->GetClass()->GetName());
			else if ((!pItem || pLoot->IsHidden()) && s_bot.lootUses > 0)
				Event("picked up the %s (gone from the ground)", s_bot.lootClass.c_str());
			s_bot.loot = 0;
			pLoot = 0;
			ChooseWeapon(pMe, true);
		}
		if (!pLoot)
		{
			// not with an enemy close by, unless it has nothing to shoot with
			int rank = 0;
			const bool armed = BestWeapon(pMe, &rank) != 0;
			if (fighting && armed)
				return false;
			// (sent somewhere: there, not to a box on the way; it stood 17 s
			// on a bed in the beach hut pressing use at one under a pillow)
			if (s_bot.order == eO_Goto && armed)
				return false;
			// (following one who walks off: with him, not to a box behind)
			if ((s_bot.order == eO_Follow || s_bot.order == eO_Free) && armed)
			{
				IActor* pLead = s_bot.leader.empty() ? HostPlayer() : ActorByName(s_bot.leader.c_str());
				if (pLead && pLead->GetHealth() > 0 && Dist2D(pLead->GetEntity()->GetWorldPos(), pos) > 10.0f)
					return false;
			}
			pLoot = FindLoot(pMe, pos, armed ? 20.0f : 45.0f);
			if (!pLoot)
				return false;
			s_bot.loot = pLoot->GetId();
			s_bot.lootClass = pLoot->GetClass()->GetName();
			s_bot.lootSince = Now();
			s_bot.lootUses = 0;
			s_bot.lootNear = 1000.0f;
			Event("goes to pick up the %s (%.0f m, at %.1f %.1f %.1f)", pLoot->GetClass()->GetName(), Dist2D(pLoot->GetWorldPos(), pos),
				pLoot->GetWorldPos().x, pLoot->GetWorldPos().y, pLoot->GetWorldPos().z);
		}
		// (the one it follows walked off meanwhile: after him, the box stays)
		if ((s_bot.order == eO_Follow || s_bot.order == eO_Free) && BestWeapon(pMe) != 0 && !errand)
		{
			IActor* pLead = s_bot.leader.empty() ? HostPlayer() : ActorByName(s_bot.leader.c_str());
			if (pLead && pLead->GetHealth() > 0 && Dist2D(pLead->GetEntity()->GetWorldPos(), pos) > 14.0f)
			{
				// (given up a minute: else back for it as soon as it is near him)
				s_bot.lootFailed[pLoot->GetId()] = Now();
				s_bot.loot = 0;
				return false;
			}
		}
		// (in reach, use pressed again and again, not taken: the hand gets
		// something else there)
		// (or no nearer to it for 7 s: the way there is not the straight one)
		if (Now() - s_bot.lootSince > (errand ? 40.0f : 20.0f) || (s_bot.lootUses >= 5 && s_bot.lootNear < 2.2f) || (s_bot.stuck >= 2 && Now() - s_bot.lootSince > 3.0f))
		{
			// out of reach: something else
			string why;
			why.Format("out of reach (its eyes came %.1f m close, use pressed %d times)", s_bot.lootNear, s_bot.lootUses);
			GiveUpLoot(pLoot, why.c_str());
			s_bot.loot = 0;
			return false;
		}
		const Vec3 at = pLoot->GetWorldPos();
		Fire(pMe, false);
		// there only when the hand can reach it: near and nothing solid
		// between (next to a container with the ammo inside it is not)
		// (toward its middle: where it lies, the floor or the shelf under it
		// is hit first; something hit right at it is what it lies on)
		IPhysicalEntity* skip[2] = { pMe->GetEntity()->GetPhysics(), pLoot->GetPhysics() };
		AABB box;
		pLoot->GetWorldBounds(box);
		const Vec3 middle = box.IsEmpty() ? at : box.GetCenter();
		const float away = eye.GetDistance(middle);
		ray_hit wall;
		const bool reach = away < 2.2f
			&& !(FirstBlock(eye, middle - eye, ent_static | ent_rigid | ent_sleeping_rigid, skip, 2, wall, eT_Walk) && wall.dist < away - 0.4f);
		s_bot.lootNear = min(s_bot.lootNear, away);
		if (!MoveTo(pMe, at, reach ? 1.0f : 0.2f, !fighting, false, ""))
		{
			if (Dist2D(at, pos) < 4.0f)
				LookAt(eye, at, 6.0f);
		}
		else
		{
			LookAt(eye, at, 6.0f);
			COffHand* pOffHand = static_cast<COffHand*>(pMe->GetWeaponByClass(CItem::sOffHandClass));
			// what the use key would take: a loose thing lying on the weapon
			// (a spade, a box, a chair) goes into the left hand instead, and
			// the others see the body keep that hand up at the head
			IEntity* pOver = 0;
			if (IWorldQuery* pQuery = pMe->GetGameObject()->GetWorldQuery())
				if (const ray_hit* pRay = pQuery->GetLookAtPoint(3.0f))
					pOver = gEnv->pEntitySystem->GetEntityFromPhysics(pRay->pCollider);
			const bool blocked = pOver && pOver != pLoot && !g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(pOver->GetId())
				&& pOver->GetPhysics() && pOver->GetPhysics()->GetType() == PE_RIGID;
			if (blocked)
			{
				if (s_bot.useBlocked <= 0.0f)
					s_bot.useBlocked = Now();
				else if (Now() - s_bot.useBlocked > 3.0f)
				{
					Event("leaves the %s: a %s lies on it", pLoot->GetClass()->GetName(), pOver->GetName());
					GiveUpLoot(pLoot, 0);
					s_bot.loot = 0;
					s_bot.useBlocked = 0.0f;
					return false;
				}
			}
			else
				s_bot.useBlocked = 0.0f;
			if (!blocked && Now() >= s_bot.useAt && (!pOffHand || pOffHand->GetOffHandState() == eOHS_INIT_STATE))
			{
				Press(pMe, g_pGame->Actions().use, true);
				Press(pMe, g_pGame->Actions().use, false);
				s_bot.useAt = Now() + 1.2f;
				++s_bot.lootUses;
			}
		}
		s_bot.doing.Format("picking up the %s", pLoot->GetClass()->GetName());
		return true;
	}

	// hurt in a fight: away from the enemy, out of its sight, down low until
	// the suit has healed it (it would die standing there); true meanwhile
	void FightStep(CPlayer* pMe, const Vec3& eye, IActor* pEnemy);

	// those who hit it within that long, alive and hostile, the newest first
	void RecentShooters(float within, std::vector<IActor*>& out)
	{
		std::vector<std::pair<float, EntityId> > list;
		for (std::map<EntityId, SThreat>::const_iterator it = s_threats.begin(); it != s_threats.end(); ++it)
			if (Now() - it->second.last < within)
				if (IActor* p = ActorOf(it->first))
					if (p->GetHealth() > 0 && Hostile(p))
						list.push_back(std::make_pair(-it->second.last, it->first));
		std::sort(list.begin(), list.end());
		out.clear();
		for (size_t i = 0; i < list.size(); ++i)
			out.push_back(ActorOf(list[i].second));
	}

	// testing: env COOP_TEST_OLD_TACTICS=1 = it falls back, cloaks off and
	// lies down from one soldier it sees as before 2026-11-03
	bool OldTactics()
	{
		static const bool s_old = getenv("COOP_TEST_OLD_TACTICS") != 0;
		return s_old;
	}

	// the fire on it lately: those who shot it, how many of them it sees (from
	// its eyes, or standing up), and whether it is outgunned - a vehicle's gun,
	// a gun's nest, three of them, or two with its armor or health going
	struct SFire
	{
		int shooters, seen;
		bool outgunned;
		IActor* pSeen;          // the nearest of them it sees
		float seenDist;
		SFire(): shooters(0), seen(0), outgunned(false), pSeen(0), seenDist(0.0f) {}
	};
	// (pAssumed: the one it fights, taken for the shooter of a hit whose shooter
	// is not known yet - the armor's energy drop comes a moment before the
	// server's word of who fired: it cloaked off "hit in the open by" nobody
	// from the one soldier it fought, the duel test of 2026-11-04)
	SFire FireOn(CPlayer* pMe, const Vec3& eye, float within, float health, float energy, IActor* pAssumed = 0)
	{
		SFire f;
		std::vector<IActor*> shooters;
		RecentShooters(within, shooters);
		if (shooters.empty() && pAssumed && pAssumed->GetHealth() > 0 && Hostile(pAssumed) && Now() - s_bot.hitAt < within)
			shooters.push_back(pAssumed);
		f.shooters = (int)shooters.size();
		const Vec3 pos = pMe->GetEntity()->GetWorldPos();
		const SStanceInfo* pStand = pMe->GetStanceInfo(STANCE_STAND);
		const Vec3 standEye(pos.x, pos.y, pos.z + (pStand && pStand->viewOffset.z > 1.0f ? pStand->viewOffset.z : 1.6f));
		for (size_t i = 0; i < shooters.size(); ++i)
		{
			IActor* p = shooters[i];
			if (p->GetLinkedVehicle() || MountedGunOf(p))
				f.outgunned = true;
			const Vec3 aim = AimPoint(p->GetEntity());
			if (Visible(pMe, eye, p->GetEntity(), aim) || Visible(pMe, standEye, p->GetEntity(), aim))
			{
				++f.seen;
				const float d = aim.GetDistance(eye);
				if (!f.pSeen || d < f.seenDist)
				{
					f.pSeen = p;
					f.seenDist = d;
				}
			}
		}
		if (f.shooters >= 3 || (f.shooters == 2 && (energy < 60.0f || health < 0.75f)))
			f.outgunned = true;
		return f;
	}

	// one (or two, the suit still strong) shooting it that it sees, itself not
	// badly hurt, no heavy gun: it shoots back, it does not run off - from one
	// soldier at full health it ran to hide, and lay "hidden" in the road
	// while he shot it (the user's game of 2026-11-03)
	bool FightsBack(const SFire& f, float health)
	{
		return !OldTactics() && f.seen > 0 && !f.outgunned && health >= 0.6f && Now() - s_bot.heavyHitAt > 20.0f;
	}

	// it chose to shoot back where it is a moment ago (no cloaked move, no fall
	// back): not running to a cover meanwhile - the run held every burst
	float s_fightsBackAt = -100.0f;

	void TellFightsBack(const SFire& f, float health, float energy, const char* instead)
	{
		static float s_toldAt = -100.0f;
		if (Now() - s_toldAt < 8.0f || !f.pSeen)
			return;
		s_toldAt = Now();
		Event("tactics: fights back at %s (%.0f m, %d of %d shooting it in sight; health %.0f %%, energy %.0f) instead of %s", f.pSeen->GetEntity()->GetName(),
			f.seenDist, f.seen, f.shooters, health * 100.0f, energy, instead);
	}

	// a head that high above its feet there: none of them sees it (something
	// solid between it and their eyes; not what their rounds fly through)
	// (and its chest under the head, a little toward him: one ray to the head
	// met a railing's top rail, the rounds went in between its bars - the
	// review of the user's game of 2026-10-26; lying, the head only)
	bool HiddenFrom(CPlayer* pMe, const Vec3& feet, float head, const std::vector<IActor*>& from)
	{
		const Vec3 p = feet + Vec3(0, 0, head);
		for (size_t i = 0; i < from.size(); ++i)
		{
			if (!from[i])
				continue;
			const Vec3 eyes = EyePos(from[i]);
			if (Visible(pMe, p, from[i]->GetEntity(), eyes, eT_Fire))
				return false;
			if (head >= 0.6f)
			{
				Vec3 toHim = eyes - p;
				toHim.z = 0.0f;
				toHim.NormalizeSafe(Vec3(0, 1, 0));
				if (Visible(pMe, p - Vec3(0, 0, 0.35f) + toHim * 0.3f, from[i]->GetEntity(), eyes, eT_Fire))
					return false;
			}
		}
		return true;
	}

	// lying there its gun would be under water: no player fires with his
	// weapon below the surface (CPlayer::CanFire). In a rice field 0.6 m deep
	// its gun lying down was 10 cm under it: it lay there "hidden" while a
	// mounted gun's gunner hit it, its bursts at him left no round (the
	// autotester's companion-mg-nest, 2026-10-24). Lying, the gun is 0.5 m
	// over its feet; crouched 1.0
	float s_wetToldAt = -100.0f;

	bool GunWetLying(const Vec3& feet)
	{
		const float water = gEnv->p3DEngine->GetWaterLevel(&feet);
		return water > WATER_LEVEL_UNKNOWN && water > feet.z + 0.35f;
	}

	// the energy a cloaked walk of that long takes (the suit drains 5 a metre
	// walking cloaked, nothing back while cloaked), with some to spare
	float CloakNeed(float metres)
	{
		return 5.0f * metres + 25.0f;
	}

	// a mode the suit refused a moment ago (SuitStep), till then
	int s_refusedMode = -1;
	float s_refusedUntil = 0.0f;

	// the suit can cloak now: the campaign gave it the mode, not refused
	// lately (else every cloaked move began again each 3 s, unarmed: the
	// way to a downed teammate without a shot back, the review)
	bool CanCloak(CPlayer* pMe)
	{
		CNanoSuit* pSuit = pMe ? pMe->GetNanoSuit() : 0;
		return pSuit && pSuit->IsModeActive(NANOMODE_CLOAK) && !(s_refusedMode == NANOMODE_CLOAK && Now() < s_refusedUntil);
	}

	// to there out of their sight (SuitStep cloaks, FightStep holds its fire,
	// the cloak ends there or when one comes close)
	void StartCloakedMove(CPlayer* pMe, const Vec3& goal, const char* why, float energy)
	{
		// (a burst still held: the next shot from the cloak takes all the
		// energy on the server, the review)
		if (pMe)
			Fire(pMe, false);
		s_bot.cloakBest = 1e9f;
		s_bot.cloakBestAt = Now();
		s_bot.cloakEscape = true;
		s_bot.cloakForRevive = false;
		s_bot.cloakGoal = goal;
		s_bot.cloakSince = Now();
		++s_bot.cloaks;
		Event("cloaks: %s (energy %.0f)", why, energy);
	}

	// a gun's nest or a vehicle's gun among those shooting it: down, not up in
	// its fire (the stuck rule's case, 13 hits of a machine gun), the review
	bool HeavyOnIt(IActor* pEnemy)
	{
		if (pEnemy && (pEnemy->GetLinkedVehicle() || MountedGunOf(pEnemy)))
			return true;
		std::vector<IActor*> recent;
		RecentShooters(3.0f, recent);
		for (size_t i = 0; i < recent.size(); ++i)
			if (recent[i]->GetLinkedVehicle() || MountedGunOf(recent[i]))
				return true;
		return false;
	}

	bool Survive(CPlayer* pMe, const Vec3& pos, const Vec3& eye, IActor* pEnemy)
	{
		// (the one its caller shoots: none with its fire held, none in the
		// revive's range, none it has no line of fire to)
		IActor* const pFought = pEnemy;
		const float health = (float)pMe->GetHealth() / (float)max(1, pMe->GetMaxHealth());
		const bool underFire = Now() - s_bot.hitAt < 2.0f;
		// shot by someone it does not see (from afar), or recovering: the
		// nearest enemy is the danger
		if (!pEnemy && (s_bot.retreating || Now() - s_bot.hitAt < 4.0f))
		{
			float best = 70.0f;
			IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
			while (IActor* pActor = it->Next())
				if (Hostile(pActor) && pActor->GetEntity()->GetWorldPos().GetDistance(pos) < best)
				{
					best = pActor->GetEntity()->GetWorldPos().GetDistance(pos);
					pEnemy = pActor;
				}
			// (one who shot it a moment ago from afar, a machine gun's nest
			// 110 m off: still the danger when the cover hides him; the
			// retreat ended at once, and it walked back into his fire)
			if (!pEnemy)
			{
				float bestFar = 150.0f;
				for (std::map<EntityId, SThreat>::const_iterator t = s_threats.begin(); t != s_threats.end(); ++t)
				{
					IActor* pShooter = Now() - t->second.last < (s_bot.retreating ? 30.0f : 10.0f) ? ActorOf(t->first) : 0;
					if (pShooter && Hostile(pShooter) && pShooter->GetEntity()->GetWorldPos().GetDistance(pos) < bestFar)
					{
						bestFar = pShooter->GetEntity()->GetWorldPos().GetDistance(pos);
						pEnemy = pShooter;
					}
				}
			}
		}
		if (!pEnemy)
		{
			if (s_bot.retreating)
			{
				s_bot.recoveredAt = Now();
				s_bot.cloakEscape = false;
				Event("the fall back is over: no enemy left about (health %d)", pMe->GetHealth());
				if (CNanoSuit* pSuit = pMe->GetNanoSuit())
					if (pSuit->GetMode() == NANOMODE_CLOAK)
						pSuit->SetMode(NANOMODE_DEFENSE);
			}
			s_bot.retreating = false;
			s_bot.retreatNowAt = -100.0f;
			return false;
		}
		// falls back badly hurt (just back from it: only when worse still);
		// back to it only healed and after a while (no running to and fro).
		// Also before the armor is gone: shot again and again, hurt, still
		// some energy, it gets away cloaked (the soldiers lose sight of it,
		// as of the player). Before, it waited for 60 % health, by then the
		// armor had taken all the energy: it never cloaked once in 9 games
		CNanoSuit* pSuit = pMe->GetNanoSuit();
		const float energy = pSuit ? pSuit->GetSuitEnergy() : 0.0f;
		const float limit = Now() - s_bot.recoveredAt < 8.0f ? 0.35f : 0.6f;
		// (a heavy gun takes 70 energy a hit: the armor gone in three, the
		// health still whole; away cloaked while there is energy left)
		// (a heavy gun: away cloaked at its first hit, while there is energy
		// for more than a second of cloak; at its second the energy was 60,
		// the cloak lasted a second)
		// (three hits of it may come before it looks: the energy 200, then 0.
		// Walking cloaked, 40 lasts a few seconds)
		const bool heavy = Now() - s_bot.heavyHitAt < 1.5f && energy >= 40.0f;
		// (a heavy gun again right after it came back: away at once, not 8 s
		// in its fire first)
		const bool pounded = (heavy && Now() - s_bot.recoveredAt > 2.0f)
			|| (HitsWithin(3.0f) >= 2 && energy >= 50.0f && (energy < 150.0f || health < 0.75f) && Now() - s_bot.recoveredAt > 8.0f);
		// (the armor gone, each hit on the health: away before it is half
		// gone, not at 60 % with four soldiers round it; not at 92 % either:
		// 4 of the user's 6 fall backs began there, 2026-10-21. 3 s after it
		// came back, not 8: it stood in fire with no armor so)
		const bool bare = HitsWithin(3.0f) >= 2 && energy < 20.0f && health < 0.8f && Now() - s_bot.recoveredAt > 3.0f;
		const bool retreatNow = Now() - s_bot.retreatNowAt < 1.0f;
		// (not from one it sees and can shoot, not badly hurt: shoots back)
		const bool heavyNow = heavy && Now() - s_bot.recoveredAt > 2.0f;
		// (the verdict of a hit holds till the next hit: one down behind his
		// sandbags a moment is no reason to run - one frame out of its sight
		// began a fall back, the review)
		static float s_fightHit = -100.0f;
		static bool s_fightOn = false;
		if (!s_bot.retreating && !heavyNow && !retreatNow && health >= limit && (pounded || bare))
		{
			const float lastHit = s_hitTimes.empty() ? -100.0f : s_hitTimes.back();
			if (lastHit != s_fightHit)
			{
				s_fightHit = lastHit;
				const SFire fire = FireOn(pMe, eye, 3.0f, health, energy);
				// (only when it does shoot back at one of them: its fire held, one
				// out of its range, no line of fire to him - it stood in his fire
				// shooting nobody, the review)
				std::map<EntityId, SThreat>::const_iterator fought = pFought ? s_threats.find(pFought->GetEntityId()) : s_threats.end();
				const bool shootsAShooter = fought != s_threats.end() && Now() - fought->second.last < 3.0f;
				s_fightOn = shootsAShooter && FightsBack(fire, health);
				if (s_fightOn)
					TellFightsBack(fire, health, energy, pounded ? "falling back (hit twice, its armor going)" : "getting down (hit twice, no armor)");
			}
			if (s_fightOn && health >= 0.6f && Now() - s_bot.heavyHitAt > 20.0f)
			{
				s_fightsBackAt = Now();
				return false;
			}
		}
		if (!s_bot.retreating && (health < limit || pounded || bare || retreatNow))
		{
			s_bot.retreatNowAt = -100.0f;
			s_bot.retreating = true;
			s_bot.retreatSince = Now();
			s_bot.retreatFrom = pos;
			// the cover it is in, or the place it is at when that hides it from
			// those shooting at it: it gets down there (each fall back was a run
			// of 4 m and more in their fire, 6 hits on the way, the user's game
			// of 2026-10-21); not from a heavy gun that shot it there
			std::vector<IActor*> shooters;
			RecentShooters(3.0f, shooters);
			if (shooters.empty())
				shooters.push_back(pEnemy);
			const bool inCover = s_bot.haveCover && Dist2D(s_bot.cover, pos) < 1.5f;
			const bool hiddenCrouching = HiddenFrom(pMe, pos, 1.0f, shooters);
			const bool hiddenLying = hiddenCrouching || (!GunWetLying(pos) && HiddenFrom(pMe, pos, 0.4f, shooters));
			const char* how = "falls back to cover";
			// (its cover only while it still hides it: one flanked is no cover;
			// never where a heavy gun just hit it: its rounds go through planks;
			// never by a vehicle shot half to pieces: the soldiers shoot it till
			// it blows, as FindCover's wrecks, the review)
			const bool byWreck = WreckNear(pos, 7.5f, 0.5f) != 0;
			if (!retreatNow && Now() - s_bot.heavyHitAt > 1.5f && hiddenLying && !byWreck)
			{
				s_bot.coverBest = 0.0f;
				s_bot.coverBestAt = Now();
				s_bot.cover = pos;
				s_bot.haveCover = true;
				s_bot.coverAt = Now();
				s_bot.coverPeek = 3;
				s_bot.coverProne = !hiddenCrouching;
				s_bot.coverReachedAt = Now();
				s_shotThrough = 0;
				how = inCover ? (s_bot.coverProne ? "lies down in its cover" : "stays down in its cover")
					: s_bot.coverProne ? "lies down where it is (hidden so)" : "gets down where it is (hidden crouching)";
			}
			else
			{
				s_bot.haveCover = false;
				s_bot.coverAskAt = 0.0f;
				// (cloaked to the cover when the energy is enough for the way:
				// the cover about 10 m off until the host's game names it; a
				// heavy gun's next hits come at once, a short way cloaked then)
				const bool closeOne = s_bot.enemy && ActorOf(s_bot.enemy) && Now() - s_bot.enemySeenAt < 1.0f
					&& ActorOf(s_bot.enemy)->GetEntity()->GetWorldPos().GetDistance(pos) < 8.0f;
				if (!s_bot.cloakEscape && !closeOne && energy >= (heavy ? 40.0f : CloakNeed(10.0f)) && CanCloak(pMe))
				{
					string why;
					why.Format("to get away to cover (health %d, %d hits in 3 s)", pMe->GetHealth(), HitsWithin(3.0f));
					StartCloakedMove(pMe, Vec3(ZERO), why.c_str(), energy);
				}
			}
			Event("hurt (health %d, energy %.0f): %s%s", pMe->GetHealth(), energy, how,
				s_bot.cloakEscape ? ", cloaked" : energy < CloakNeed(10.0f) ? " (no energy for the cloak)" : "");
		}
		// (a heavy gun about: back only with the suit charged again, not
		// into its fire with the armor half gone, each hit on the health)
		else if (s_bot.retreating && ((Now() - s_bot.heavyHitAt > 20.0f || energy >= 120.0f) && ((health > 0.95f && Now() - s_bot.retreatSince > 6.0f)
			|| (health > 0.85f && energy > 80.0f && Now() - s_bot.retreatSince > 12.0f)) || Now() - s_bot.retreatSince > 40.0f))
		{
			s_bot.cloakEscape = false;
			s_bot.proneUntil = 0.0f;
			s_bot.retreating = false;
			s_bot.recoveredAt = Now();
			Event("recovered (health %d): back to it", pMe->GetHealth());
		}
		if (!s_bot.retreating)
			return false;
		const Vec3 enemyAim = AimPoint(pEnemy->GetEntity());
		const bool seen = Visible(pMe, eye, pEnemy->GetEntity(), enemyAim);
		// one in sight within 30 m: shot at while it falls back, not run from
		// with its back to him (it fell back past a shotgunner without a shot;
		// riflemen 12-27 m off hit it 8 times in a row with no shot back, the
		// user's game of 2026-10-18). Cloaked, only one right in its way (a
		// shot gives it away)
		// (a cloak on its way counts too: SuitStep switches to it only at the
		// end of this think, and a shot at 20 m took the cloak back at once)
		const bool cloakedNow = pSuit && pSuit->GetMode() == NANOMODE_CLOAK;
		// (a cloak wanted that did not come: SuitStep gives it up after 3 s)
		const float enemyDist = enemyAim.GetDistance(eye);
		const bool engage = seen && enemyDist < (cloakedNow || s_bot.cloakEscape ? 8.0f : 30.0f) && !pEnemy->GetLinkedVehicle();
		// (over 10 m a moving rifle's spread holds every burst: it stops for
		// 0.7 s of every 2 to shoot, then goes on; it moves first, out of the
		// fire that started the retreat, and stops only while the spread
		// holds a burst back)
		const bool standToShoot = engage && enemyDist > 10.0f && Now() - s_bot.spreadHeldAt < 0.3f
			&& fmodf(Now() - s_bot.retreatSince, 2.0f) >= 1.3f;
		if (engage)
			FightStep(pMe, eye, pEnemy);
		else
			Fire(pMe, false);
		s_bot.fightBack += gEnv->pTimer->GetFrameTime();
		if (!s_bot.haveCover)
			AskCover(pEnemy);
		if (s_bot.haveCover)
			if (IVehicle* pWreck = CoverByWreck())
			{
				Event("its cover is by %s, shot half to pieces (%.2f): another one", pWreck->GetEntity()->GetName(), DamageOf(pWreck));
				s_bot.haveCover = false;
				s_bot.coverAskAt = Now() + 1.0f;
				return true;
			}
		if (s_bot.haveCover)
		{
			// (cloaked it does not sprint: the energy went in two seconds so)
			const bool cloaked = pSuit && pSuit->GetMode() == NANOMODE_CLOAK;
			if (s_bot.cloakEscape && s_bot.cloakGoal.IsZero())
				s_bot.cloakGoal = s_bot.cover;
			// (stuck short of its cover in their fire: down where it is. It
			// stood 2 m before one, blocked at the knees, and took 13 hits of
			// a machine gun; the autotester's companion-crossfire-camp)
			// (along the way to it: round a rock the straight line grows first)
			const float toCover = CoverLeft(pos);
			if (toCover < s_bot.coverBest - 0.3f || toCover <= 0.0f)
			{
				s_bot.coverBest = toCover;
				s_bot.coverBestAt = Now();
			}
			else if (Now() - s_bot.coverBestAt > 2.0f && Now() - s_bot.hitAt < 2.0f)
			{
				Event("cannot get to its cover (%.0f m) under fire: down where it is", toCover);
				BadCover(s_bot.cover);
				s_bot.haveCover = false;
				s_bot.coverAskAt = Now() + 3.0f;
				s_bot.retreatSince = min(s_bot.retreatSince, Now() - 4.0f);
				return true;
			}
			// (no nearer to it for long, not hit: another one - it went to and
			// fro at the side of the car it was to hide in, the user's game)
			else if (Now() - s_bot.coverBestAt > 5.0f)
			{
				Event("cannot get to its cover (%.0f m, no nearer for 5 s): another one", toCover);
				BadCover(s_bot.cover);
				s_bot.haveCover = false;
				s_bot.coverAskAt = Now() + 1.0f;
				return true;
			}
			// (far to its cover under fire with no armor: that run is death with
			// the gun down - 15 m round to a cover 11 m off, three of them
			// shooting, health 157 to 4 on the way and not a shot, the test of
			// 2026-11-03 on the user's Mine checkpoint. Down where it is,
			// shooting back; the cover again once they let up. Not under a
			// vehicle's gun or a gun's nest: lying in the open there it shot
			// nothing - no APC gunner, no nest past 30 m - the review)
			if (!OldTactics() && !cloaked && !s_bot.cloakEscape && energy < 40.0f && toCover > 8.0f && Now() - s_bot.hitAt < 2.0f
				&& Now() - s_bot.heavyHitAt > 20.0f && !HeavyOnIt(pEnemy))
			{
				Event("its cover %.0f m off under fire, no armor: fights back from where it is", toCover);
				s_bot.haveCover = false;
				s_bot.coverAskAt = Now() + 4.0f;
				s_bot.retreatSince = min(s_bot.retreatSince, Now() - 4.0f);
				return true;
			}
			if (!MoveTo(pMe, s_bot.cover, 0.8f, !cloaked && !s_bot.cloakEscape, false, ""))
			{
				s_bot.coverReachedAt = -1.0f;
				if (standToShoot)
				{
					s_ctl.moveDir.zero();
					s_ctl.sprint = false;
				}
				// (shooting one close by: its aim stays on him, it strafes)
				if (!engage)
				{
					s_ctl.look = true;
					s_ctl.yaw = Yaw(s_ctl.moveDir.GetLengthSquared() > 0.01f ? s_ctl.moveDir : s_bot.cover - pos);
					s_ctl.pitch = 0.0f;
					s_ctl.turnRate = 6.0f;
				}
				s_bot.doing.Format("running to cover (health %d, %.0f m)", pMe->GetHealth(), Dist2D(s_bot.cover, pos));
			}
			else
			{
				// in cover: down low (lying down where crouching does not hide
				// it), watching where the danger is (out of their sight the
				// armor again: it heals faster in it; SuitStep ends the cloak)
				if (s_bot.coverReachedAt < 0.0f)
					s_bot.coverReachedAt = Now();
				// (up for 2 s shooting back at one who hits it there, then down at
				// least 1.2 s: not up and down with each frame's eye, the review)
				const bool poppedUp = !OldTactics() && Now() < s_bot.popUpUntil && health > 0.4f;
				const bool lying = !poppedUp && (s_bot.coverProne || Now() < s_bot.proneUntil);
				s_ctl.crouch = !lying && !poppedUp;
				s_ctl.prone = lying;
				LookAt(eye, enemyAim, 3.0f);
				s_bot.doing.Format("in cover, recovering (health %d%s)", pMe->GetHealth(), lying ? ", lying down" : "");
				// (a soldier on foot in sight, itself not nearly dead: shot at
				// from down there, not a heavy gun's vehicle; it sat out most of
				// the fight recovering, two hits in two minutes. Not only when
				// nobody hit it for a second: one hitting it once a second kept
				// that gate shut for good)
				if (seen && !pEnemy->GetLinkedVehicle() && health > 0.4f
					&& !(pSuit && pSuit->GetMode() == NANOMODE_CLOAK))
				{
					FightStep(pMe, eye, pEnemy);
					s_bot.doing.Format("in cover, recovering, shooting %s (health %d)", pEnemy->GetEntity()->GetName(), pMe->GetHealth());
				}
				// (hit down there by one it sees standing up, not outgunned: up and
				// shoots back - it lay there 15 s and took 47 hits, the user's game)
				else if (!OldTactics() && Now() - s_bot.hitAt < 1.5f && health > 0.4f && Now() - s_bot.coverReachedAt > 0.7f
					&& s_bot.hitAt > s_bot.coverReachedAt + 0.5f && !(pSuit && pSuit->GetMode() == NANOMODE_CLOAK) && Now() - s_bot.heavyHitAt > 20.0f
					&& Now() - s_bot.popUpUntil > 1.2f)
				{
					// (hit after it got down there; outgunned by all who shot it in
					// the 3 s that sent it down, not only the last one's 1.5 s: it
					// stood up in front of the three that made it fall back, the
					// review)
					const SFire fire = FireOn(pMe, eye, 3.0f, health, energy);
					if (fire.pSeen && !fire.outgunned)
					{
						s_ctl.crouch = false;
						s_ctl.prone = false;
						s_bot.proneUntil = 0.0f;
						s_bot.popUpUntil = Now() + 2.0f;
						FightStep(pMe, eye, fire.pSeen);
						TellFightsBack(fire, health, energy, "staying down where it is hit");
						s_bot.doing.Format("up in its cover, shooting %s who hits it there (health %d)", fire.pSeen->GetEntity()->GetName(), pMe->GetHealth());
						return true;
					}
				}
				// no cover from those shooting at it there: lying down, if that
				// hides it, else another cover. Only once it is down there (on
				// arrival it still stood, the cover was for a crouching head:
				// it hopped from cover to cover 4 m at a time away from the
				// fight), and only for one who hit it a moment ago and sees its
				// head now, not for the one it aims at
				const float eyeUp = eye.z - pos.z;
				// (a heavy gun's rounds through what hid it: no cover here)
				if (Now() - s_bot.heavyHitAt < 1.0f && Now() - s_bot.coverReachedAt > 0.5f)
				{
					s_bot.haveCover = false;
					s_bot.coverAskAt = 0.0f;
					Event("a heavy gun hits it in its cover: another one");
					return true;
				}
				// (down there: a head still on its way down is not lying yet)
				const bool settled = Now() - s_bot.coverReachedAt > 0.7f && eyeUp < (lying ? 0.7f : 1.3f);
				// (hit there twice by one its rays say cannot see it: it stops
				// nothing of his. Behind the warehouse's railing it sat 11 s and
				// took 25 hits, the user's game of 2026-10-26)
				if (settled && s_shotThrough >= 2 && Now() - s_shotThroughAt < 1.5f)
				{
					Event("shot in cover %d times by one its rays say cannot see it: no cover from his rounds, another one", s_shotThrough);
					BadCover(s_bot.cover, true);
					s_shotThrough = 0;
					s_bot.haveCover = false;
					s_bot.coverAskAt = 0.0f;
					return true;
				}
				if (settled && Now() - s_bot.hitAt < 1.5f)
				{
					std::vector<IActor*> shooters;
					RecentShooters(1.5f, shooters);
					if (!shooters.empty() && !HiddenFrom(pMe, pos, eyeUp, shooters))
					{
						if (!lying && !GunWetLying(pos) && HiddenFrom(pMe, pos, 0.4f, shooters))
						{
							s_bot.proneUntil = Now() + 6.0f;
							s_bot.coverReachedAt = Now();
							Event("shot in cover by %s: lies down there", shooters[0]->GetEntity()->GetName());
						}
						else if (Dist2D(pos, s_bot.retreatFrom) > 14.0f)
						{
							// (two moves in this fall back already: down where it is)
							s_bot.proneUntil = Now() + 6.0f;
							s_bot.coverReachedAt = Now();
							Event("shot in cover by %s, %.0f m from where it fell back: stays down there", shooters[0]->GetEntity()->GetName(), Dist2D(pos, s_bot.retreatFrom));
						}
						else
						{
							BadCover(s_bot.cover, true);
							s_bot.haveCover = false;
							s_bot.coverAskAt = 0.0f;
							Event("shot in cover by %s: another one", shooters[0]->GetEntity()->GetName());
						}
					}
				}
			}
			return true;
		}
		// no cover known yet and far enough from where it fell back, or held
		// to a downed teammate: down where it is, shooting back from there,
		// asking again (it sprinted 18 m into a machine gun's fire toward the
		// host 285 m off, the user's game of 2026-10-21)
		const bool ranEnough = Dist2D(pos, s_bot.retreatFrom) > 8.0f || Now() - s_bot.retreatSince > 3.5f
			|| (s_tetherRadius > 0.0f && Dist2D(pos, s_tether) > max(s_tetherRadius, Dist2D(s_bot.retreatFrom, s_tether) + 1.0f));
		// (not down by a vehicle shot half to pieces: away from it first - its
		// cover by one given up, it lay down right there; out of their sight
		// too: behind the car it neither saw them nor was hit, and crouched by
		// it while they shot it, the review. Away from all of them within
		// 8.5 m - between two it went to and fro; out of their sight crouched,
		// not sprinting, and only while the next step still hides it - it
		// walked out into their sight; held to a downed teammate it keeps to
		// him, as falling back; the review)
		IVehicle* pWreckHere = 0;
		Vec3 fromWrecks(ZERO);
		{
			float nearest = 100.0f;
			IVehicleIteratorPtr pVs = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
			while (IVehicle* pV = pVs->Next())
				if (WreckBy(pV, pos, 8.5f, 0.5f))
				{
					Vec3 off = pos - pV->GetEntity()->GetWorldPos();
					off.z = 0.0f;
					const float len = max(off.GetLength(), 0.5f);
					fromWrecks += off / (len * len);
					if (len < nearest)
					{
						nearest = len;
						pWreckHere = pV;
					}
				}
		}
		bool wreckStep = false;
		const bool exposed = underFire || seen;
		if (pWreckHere)
		{
			// (between two as far: sideways)
			if (fromWrecks.GetLength() < 0.02f)
			{
				const Vec3 off = pos - pWreckHere->GetEntity()->GetWorldPos();
				fromWrecks = Vec3(-off.y, off.x, 0.0f);
			}
			fromWrecks.NormalizeSafe(Vec3(0, 1, 0));
			if (s_tetherRadius > 0.0f)
			{
				Vec3 toBody = s_tether - pos;
				toBody.z = 0;
				if (toBody.GetLength() > s_tetherRadius * 0.6f)
					fromWrecks = (fromWrecks + toBody.GetNormalizedSafe(fromWrecks)).GetNormalizedSafe(fromWrecks);
			}
			// (the step it takes: round what is in the way, tested so - the way
			// wanted was hidden, the one round a wall not, the review)
			fromWrecks = Steer(pMe, pos, fromWrecks);
			wreckStep = exposed;
			if (!exposed)
			{
				std::vector<IActor*> from;
				RecentShooters(8.0f, from);
				from.push_back(pEnemy);
				wreckStep = HiddenFrom(pMe, pos + fromWrecks, 1.0f, from);
			}
		}
		if (wreckStep)
		{
			s_ctl.moveDir = fromWrecks;
			s_ctl.sprint = exposed && !engage;
			s_ctl.crouch = !exposed;
			if (!engage)
				LookAt(eye, enemyAim, 3.0f);
			s_bot.doing.Format("away from %s, shot half to pieces (health %d)", pWreckHere->GetEntity()->GetName(), pMe->GetHealth());
			static float s_wreckToldAt = -100.0f;
			if (Now() - s_wreckToldAt > 10.0f)
			{
				s_wreckToldAt = Now();
				Event("by %s, shot half to pieces (%.2f), %s: away from it", pWreckHere->GetEntity()->GetName(), DamageOf(pWreckHere),
					exposed ? "under fire" : "out of their sight");
			}
		}
		else if ((underFire || seen) && ranEnough && !OldTactics() && health >= 0.35f && !HeavyOnIt(pEnemy) && Now() - s_bot.heavyHitAt > 20.0f
			&& (Now() < s_bot.upUntil || Visible(pMe, Vec3(pos.x, pos.y, pos.z + 1.0f), pEnemy->GetEntity(), enemyAim)
				|| Visible(pMe, Vec3(pos.x, pos.y, pos.z + 1.6f), pEnemy->GetEntity(), enemyAim)))
		{
			// (lying its eyes were 0.5 m up: it saw nobody and shot nobody, in the
			// road with soldiers 6-17 m off, the user's game of 2026-11-03. He
			// ducks behind his crate a moment: it stays up, ready for his next
			// peek - down and up with each of them, the review)
			const bool sees10 = Visible(pMe, Vec3(pos.x, pos.y, pos.z + 1.0f), pEnemy->GetEntity(), enemyAim);
			const bool sees16 = !sees10 && Visible(pMe, Vec3(pos.x, pos.y, pos.z + 1.6f), pEnemy->GetEntity(), enemyAim);
			if (sees10 || sees16)
			{
				s_bot.upUntil = Now() + 3.0f;
				s_bot.upCrouched = sees10;
			}
			const bool crouchSees = s_bot.upCrouched;
			s_ctl.moveDir.zero();
			s_ctl.sprint = false;
			s_ctl.crouch = crouchSees;
			s_ctl.prone = false;
			s_bot.proneUntil = 0.0f;
			// (engage: Survive's FightStep ran already this think)
			if (!engage)
				FightStep(pMe, eye, pEnemy);
			static float s_crouchToldAt = -100.0f;
			if (Now() - s_crouchToldAt > 10.0f)
			{
				s_crouchToldAt = Now();
				Event("no cover close by: %s, shooting back at %s (%.0f m)", crouchSees ? "crouched" : "standing", pEnemy->GetEntity()->GetName(), enemyDist);
			}
			s_bot.doing.Format("no cover close by: %s, shooting back (health %d)", crouchSees ? "crouched" : "standing", pMe->GetHealth());
		}
		else if ((underFire || seen) && ranEnough)
		{
			s_ctl.moveDir.zero();
			s_ctl.sprint = false;
			s_ctl.prone = true;
			// (it stays down: lying it is out of their sight, and up again it
			// was in it; down and up every second, the review)
			s_bot.proneUntil = Now() + 4.0f;
			s_bot.proneSeconds += gEnv->pTimer->GetFrameTime();
			if (!engage)
				LookAt(eye, enemyAim, 3.0f);
			s_bot.doing.Format("no cover close by: lying down, shooting back (health %d)", pMe->GetHealth());
		}
		else if (underFire || seen)
		{
			// no cover known yet: away from all of them (not from one into
			// the arms of the others), toward the one it follows
			Vec3 away(ZERO);
			IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
			while (IActor* pActor = it->Next())
			{
				if (!Hostile(pActor))
					continue;
				Vec3 d = pos - pActor->GetEntity()->GetWorldPos();
				d.z = 0;
				const float len = d.GetLength();
				if (len > 0.1f && len < 70.0f)
					away += d / (len * len);
			}
			away.NormalizeSafe(Vec3(0, 1, 0));
			// toward the one it follows, if he is not closer to the danger
			// (not toward one far off: that was a run across the field)
			if (IActor* pLeader = HostPlayer())
			{
				Vec3 toLeader = pLeader->GetEntity()->GetWorldPos() - pos;
				toLeader.z = 0;
				const Vec3 danger = pEnemy->GetEntity()->GetWorldPos();
				if (pLeader->GetHealth() > 0 && toLeader.GetLength() > 6.0f && toLeader.GetLength() < 40.0f
					&& Dist2D(pLeader->GetEntity()->GetWorldPos(), danger) > Dist2D(pos, danger))
					away = (away + toLeader.GetNormalized() * 0.6f).GetNormalizedSafe(away);
			}
			// (held to a downed teammate: sideways round him, not away)
			if (s_tetherRadius > 0.0f)
			{
				Vec3 toBody = s_tether - pos;
				toBody.z = 0;
				if (toBody.GetLength() > s_tetherRadius * 0.6f)
					away = (away + toBody.GetNormalizedSafe(away)).GetNormalizedSafe(away);
			}
			s_ctl.moveDir = standToShoot ? Vec3(ZERO) : Steer(pMe, pos, away);
			// (shooting one close by: it backs off with its aim on him, not
			// running off with its back to him, uncloaked for that shot)
			if (engage)
				s_ctl.sprint = false;
			else
			{
				s_ctl.sprint = !(pSuit && pSuit->GetMode() == NANOMODE_CLOAK);
				s_ctl.look = true;
				s_ctl.yaw = Yaw(s_ctl.moveDir);
				s_ctl.pitch = 0.0f;
				s_ctl.turnRate = 6.0f;
			}
			s_bot.doing.Format("falling back (health %d)", pMe->GetHealth());
		}
		else
		{
			// (lying down where it lay down: out of sight only so)
			s_ctl.prone = Now() < s_bot.proneUntil;
			s_ctl.crouch = !s_ctl.prone;
			LookAt(eye, enemyAim, 3.0f);
			// (out of their sight: the armor again, it recharges and heals in
			// it; cloaked the energy only went down)
			if (Now() - s_bot.hitAt > 2.0f && !s_bot.cloakForRevive)
				s_bot.cloakEscape = false;
			s_bot.doing.Format("out of sight, recovering (health %d%s)", pMe->GetHealth(), s_ctl.prone ? ", lying down" : "");
		}
		return true;
	}

	// the weapon's sights: up while FightStep wants them (up from cover, a
	// target far off) and it does not move this frame; down otherwise (in
	// the sights it walks at a third of its speed). Not up and down faster
	// than every 0.8 s
	void ZoomStep(CPlayer* pMe)
	{
		IItem* pItem = pMe && !pMe->GetLinkedVehicle() ? pMe->GetCurrentItem() : 0;
		IWeapon* pWeapon = pItem ? pItem->GetIWeapon() : 0;
		if (!pWeapon)
			return;
		// (down at once to run: a third of its speed to cover otherwise)
		const bool moves = s_ctl.moveDir.GetLengthSquared() >= 0.01f || s_ctl.sprint;
		if (Now() < s_bot.zoomAt && !moves)
			return;
		static ICVar* pZoom = gEnv->pConsole->GetCVar("coop_agent_zoom");
		const bool want = s_bot.zoomWant && (!pZoom || pZoom->GetIVal()) && !moves && pMe->GetHealth() > 0;
		if (want && !pWeapon->IsZoomed() && !pWeapon->IsZooming())
		{
			pWeapon->StartZoom(pMe->GetEntityId(), 1);
			s_bot.zoomAt = Now() + 0.8f;
		}
		else if (!want && (pWeapon->IsZoomed() || pWeapon->IsZooming()))
		{
			pWeapon->StopZoom(pMe->GetEntityId());
			s_bot.zoomAt = Now() + 0.8f;
		}
	}

	// the suit's mode: armor (the only one that takes hits for it), but for
	// short moves another one and back: cloaked to get away (no shot while
	// cloaked: a shot uncloaks), speed to catch up with the one it follows
	// far off or to a downed teammate with nobody about, strength for a
	// jump onto what it can not step onto and for a blow at one right next
	// to it. Never in a vehicle, never down
	void SuitStep(CPlayer* pMe, const Vec3& pos, IActor* pLeader, IActor* pEnemy)
	{
		CNanoSuit* pSuit = pMe->GetNanoSuit();
		if (!pSuit || pMe->GetHealth() <= 0)
			return;
		static float s_switchAt = 0.0f;
		const float now = Now();
		const float energy = pSuit->GetSuitEnergy();
		const ENanoMode mode = pSuit->GetMode();
		static const char* const s_modes[] = { "speed", "strength", "cloak", "armor" };
		// (changed by something else: the suit out of energy, a fall back
		// ended, the agent; logged too, the cloak's end went unseen so)
		static int s_seenMode = -1;
		if (s_seenMode >= 0 && s_seenMode != (int)mode)
		{
			CryLogAlways("[CoopAgent] suit: %s -> %s (not its choice; energy %.0f, health %d)", (unsigned)s_seenMode < 4 ? s_modes[s_seenMode] : "?",
				(unsigned)mode < 4 ? s_modes[mode] : "?", energy, pMe->GetHealth());
			// (the suit itself let go of the cloak, out of energy below 20:
			// one escape, one cloak; else cloaked again at 25 for a moment, too
			// short for the soldiers' eyes, and again)
			if (s_seenMode == NANOMODE_CLOAK)
				s_bot.cloakEscape = false;
		}
		s_seenMode = (int)mode;
		// (the AI agent chose a mode: kept a while)
		if (now < s_bot.suitHoldUntil)
			return;
		// (as MoveTo arms a strength jump: an enemy seen lately, not one it
		// only remembers; else a jump it armed was never made)
		const bool threatened = s_bot.retreating || now - s_bot.hitAt < 6.0f || (s_bot.enemy && now - s_bot.enemySeenAt < 8.0f);
		// (no speed while a fight goes on round it: it left its cover in
		// speed toward a downed teammate 17 m off, a rifleman 20 m away hit
		// it at once, the armor's energy half gone; the user's game of
		// 2026-10-21. One who shot it in the last 20 s and is still about
		// within 80 m counts, so does an enemy seen in the last 15 s)
		// (and the 5 s after its own revive or a load: hits while it cannot be
		// hurt come with no damage indicator, it ran in speed into them)
		bool inFight = threatened || now - s_bot.hitAt < 10.0f || (s_bot.enemy && now - s_bot.enemySeenAt < 15.0f) || now - s_bot.freshAt < 5.0f;
		for (std::map<EntityId, SThreat>::const_iterator t = s_threats.begin(); t != s_threats.end() && !inFight; ++t)
			if (now - t->second.last < 20.0f)
				if (IActor* pShooter = ActorOf(t->first))
					inFight = pShooter->GetHealth() > 0 && Hostile(pShooter) && pShooter->GetEntity()->GetWorldPos().GetDistance(pos) < 80.0f;
		ENanoMode want = NANOMODE_DEFENSE;
		const char* why = "the default";
		IActor* pDowned = s_bot.order == eO_Hold || s_bot.order == eO_Goto ? 0 : DownedTeammate(pMe, pos, 200.0f);
		// (a teammate down only a moment, or seen down right after its own
		// load or revive, is the old state of his player: twice after an
		// everybody-down load it switched to speed for the host who was up)
		if (pDowned)
		{
			std::map<EntityId, float>::const_iterator d = s_bot.downAt.find(pDowned->GetEntityId());
			if (now - s_bot.freshAt < 3.0f || (d != s_bot.downAt.end() && now - d->second < 1.0f))
				pDowned = 0;
		}
		// the cloaked move: over at its end, or when one comes close it has
		// to shoot (a shot from the cloak takes all the energy), or when the
		// suit did not cloak, or after long
		if (s_bot.cloakEscape)
		{
			const char* over = 0;
			string overWhy;
			IActor* pFoe = ActorOf(s_bot.enemy);
			// (within 6 m a soldier sees through the cloak)
			const bool foeClose = pFoe && pFoe->GetHealth() > 0 && now - s_bot.enemySeenAt < 0.5f
				&& pFoe->GetEntity()->GetWorldPos().GetDistance(pos) < 6.0f;
			// (in whatever cover it is now: the cover may have changed on the
			// way; a revive's cloak ends when nobody is down any more, Think)
			if (!s_bot.cloakForRevive && s_bot.haveCover && Dist2D(s_bot.cover, pos) < 1.5f)
				over = "in its cover";
			else if (!s_bot.cloakForRevive && !s_bot.cloakGoal.IsZero() && Dist2D(s_bot.cloakGoal, pos) < 1.5f)
				over = "there";
			else if (foeClose)
			{
				overWhy.Format("%s %.0f m off: shoots him", pFoe->GetEntity()->GetName(), pFoe->GetEntity()->GetWorldPos().GetDistance(pos));
				over = overWhy.c_str();
			}
			else if (s_bot.cloakGoal.IsZero() && !s_bot.haveCover && now - s_bot.cloakSince > 3.0f)
				over = "no cover named";
			else if (mode != NANOMODE_CLOAK && now - s_bot.cloakSince > 3.0f)
				over = "the suit did not cloak";
			else if (!s_bot.cloakForRevive && !s_bot.cloakGoal.IsZero() && now - s_bot.cloakBestAt > 2.5f)
				over = "it gets no closer to where it went";
			else if (now - s_bot.cloakSince > 15.0f)
				over = "15 s";
			if (over)
			{
				s_bot.cloakEscape = false;
				CryLogAlways("[CoopAgent] the cloaked move is over (%s; energy %.0f)", over, energy);
			}
		}
		if (s_bot.cloakEscape && !s_bot.cloakGoal.IsZero() && Dist2D(s_bot.cloakGoal, pos) < s_bot.cloakBest - 0.3f)
		{
			s_bot.cloakBest = Dist2D(s_bot.cloakGoal, pos);
			s_bot.cloakBestAt = now;
		}
		if (mode == NANOMODE_CLOAK)
			s_bot.cloakSeconds += gEnv->pTimer->GetFrameTime();
		const bool boarding = !pMe->GetLinkedVehicle() && now - s_boardingAt < 1.0f;
		if (pMe->GetLinkedVehicle())
			why = "in a vehicle";
		else if (boarding)
			why = "getting into a vehicle";
		else if (s_heavy.phase != 0 && s_heavy.phase != 1 && s_heavy.phase != 11 && s_heavy.phase != 14)
			why = "the LAW or C4 in use";
		else if (s_bot.strengthJumpAt >= 0.0f && now - s_bot.strengthJumpAt < 2.5f && energy >= 50.0f && !threatened)
		{
			want = NANOMODE_STRENGTH;
			why = "a jump onto what is in the way";
		}
		else if (now < s_bot.meleeWantUntil && energy >= 40.0f)
		{
			want = NANOMODE_STRENGTH;
			why = "a blow at one right next to it";
		}
		else if (s_bot.cloakEscape && energy > (mode == NANOMODE_CLOAK ? 21.0f : 25.0f))
		{
			want = NANOMODE_CLOAK;
			why = s_bot.cloakForRevive ? "to a downed teammate out of their sight" : s_bot.retreating ? "getting away out of their sight" : "to cover out of their sight";
		}
		else if (!inFight && pDowned && Dist2D(pDowned->GetEntity()->GetWorldPos(), pos) > 15.0f && energy > (mode == NANOMODE_SPEED ? 40.0f : 100.0f))
		{
			want = NANOMODE_SPEED;
			why = "to a downed teammate";
		}
		else if (!inFight && pLeader && (s_bot.order == eO_Free || s_bot.order == eO_Follow) && pLeader->GetHealth() > 0 && s_heavy.phase == 0 && !s_chase
			&& Dist2D(pLeader->GetEntity()->GetWorldPos(), pos) > (mode == NANOMODE_SPEED ? 12.0f : 30.0f) && energy > (mode == NANOMODE_SPEED ? 50.0f : 120.0f))
		{
			want = NANOMODE_SPEED;
			why = "catching up";
		}
		// (a mode the suit refused a moment ago: armor meanwhile)
		if ((int)want == s_refusedMode && now < s_refusedUntil)
		{
			want = NANOMODE_DEFENSE;
			why = "the default (that mode refused)";
		}
		if (want == mode)
			return;
		// (into the cloak with the trigger let go: a shot already due would
		// be fired from the cloak, the review; next frame)
		if (want == NANOMODE_CLOAK && (s_bot.attackHeld || s_firePressed))
		{
			Fire(pMe, false);
			return;
		}
		// (not to and fro: a while between switches, but armor at once when
		// shot at)
		if (now < s_switchAt && !(want == NANOMODE_DEFENSE && (threatened || boarding || pMe->GetLinkedVehicle())) && !(want == NANOMODE_STRENGTH && now < s_bot.meleeWantUntil))
			return;
		// (leaving the cloak itself, at 21: that escape is over, one cloak)
		if (mode == NANOMODE_CLOAK && want != NANOMODE_CLOAK && want != NANOMODE_STRENGTH)
			s_bot.cloakEscape = false;
		if (pSuit->SetMode(want))
		{
			if (mode == NANOMODE_CLOAK)
				s_bot.uncloakAt = now;
			s_seenMode = (int)want;
			s_switchAt = now + 1.5f;
			++s_bot.suitSwitches;
			CryLogAlways("[CoopAgent] suit: %s -> %s (%s; energy %.0f, health %d)", (unsigned)mode < 4 ? s_modes[mode] : "?", (unsigned)want < 4 ? s_modes[want] : "?",
				why, energy, pMe->GetHealth());
			if (want == NANOMODE_SPEED)
				s_ctl.sprint = true;
		}
		else
		{
			// (refused: a mode the campaign took away; it never cloaked so)
			s_refusedMode = (int)want;
			s_refusedUntil = now + 10.0f;
			if (want != NANOMODE_DEFENSE && mode != NANOMODE_DEFENSE && threatened && pSuit->SetMode(NANOMODE_DEFENSE))
			{
				s_seenMode = NANOMODE_DEFENSE;
				s_switchAt = now + 1.5f;
				++s_bot.suitSwitches;
				CryLogAlways("[CoopAgent] suit: %s -> armor (%s refused; energy %.0f, health %d)", (unsigned)mode < 4 ? s_modes[mode] : "?",
					(unsigned)want < 4 ? s_modes[want] : "?", energy, pMe->GetHealth());
			}
			static float s_refusedAt = -100.0f;
			if (now - s_refusedAt > 10.0f)
			{
				s_refusedAt = now;
				CryLogAlways("[CoopAgent] suit: %s refused (%s; modes given: speed %d strength %d cloak %d armor %d; energy %.0f)",
					(unsigned)want < 4 ? s_modes[want] : "?", why, (int)pSuit->IsModeActive(NANOMODE_SPEED), (int)pSuit->IsModeActive(NANOMODE_STRENGTH),
					(int)pSuit->IsModeActive(NANOMODE_CLOAK), (int)pSuit->IsModeActive(NANOMODE_DEFENSE), energy);
			}
		}
	}

	// a thin upright thing right ahead (a fence, a closed gate, a wall) low enough
	// to jump over, the ground going on behind it about as high, the air over it
	// free. (Static only: not what moves when it is jumped at. A strength jump
	// lifts the feet 3.1-3.5 m on flat ground, not 4.7; the far side no lower than
	// half a metre: a fall from over a fence and a drop beyond hurts)
	bool FenceAhead(CPlayer* pMe, const Vec3& pos, const Vec3& dir, float& height, float& thick, float& faceDist, Vec3& across, Vec3& face)
	{
		IPhysicalEntity* pSkip = pMe->GetEntity()->GetPhysics();
		ray_hit low, high;
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 0.6f), dir * 1.2f, ent_static, WALK_GEOM, &low, 1, &pSkip, pSkip ? 1 : 0)
			|| !gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 1.15f), dir * 1.2f, ent_static, WALK_GEOM, &high, 1, &pSkip, pSkip ? 1 : 0))
			return false;
		if (fabsf(low.n.z) > 0.5f || fabsf(high.n.z) > 0.5f)
			return false;
		across = -low.n;
		across.z = 0.0f;
		if (across.GetLength() < 0.1f)
			return false;
		across.Normalize();
		face = low.pt;
		const int ents = ent_static | ent_terrain;
		// its top, how thick it is: rays down just behind its face, from under
		// what may span it overhead
		float top = -1.0f, through = -1.0f;
		for (float off = 0.02f; off <= 0.8f; off += 0.15f)
		{
			const Vec3 at = face + across * off;
			ray_hit down;
			if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, pos.z + 4.2f), Vec3(0, 0, -5.0f), ents, WALK_GEOM, &down, 1, &pSkip, pSkip ? 1 : 0))
				continue;
			const float h = down.pt.z - pos.z;
			if (h <= 0.9f)
			{
				through = off;
				break;
			}
			top = max(top, h);
		}
		if (through < 0.0f || top < 1.1f || top > 3.3f)
			return false;
		// the ground behind it, all along where it comes down (the body lands about
		// 2 m past: a strip along a quay, a terrace would have it off the edge)
		for (float past = 0.6f; past <= 2.5f; past += 0.6f)
		{
			const Vec3 beyond = face + across * (through + past);
			ray_hit floor;
			if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(beyond.x, beyond.y, pos.z + 2.0f), Vec3(0, 0, -3.0f), ents, WALK_GEOM, &floor, 1, &pSkip, pSkip ? 1 : 0))
				return false;
			if (fabsf(floor.pt.z - pos.z) > 0.5f)
				return false;
			const float water = gEnv->p3DEngine->GetWaterLevel(&floor.pt);
			if (water > WATER_LEVEL_UNKNOWN && water > floor.pt.z + 0.3f)
				return false;
		}
		// the air over it and over its own head
		ray_hit air;
		const Vec3 overTop = face + across * 0.02f;
		if (gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(overTop.x, overTop.y, pos.z + top + 0.05f), Vec3(0, 0, 1.6f), ents, WALK_GEOM, &air, 1, &pSkip, pSkip ? 1 : 0))
			return false;
		if (!HeadRoom(pMe, pos, top + 0.3f))
			return false;
		// (and the way over it, the height the body goes through: a door under a
		// lintel in a wall taller than the rays down start from looks just like it,
		// the review)
		const float wayOver = low.dist + through + 0.5f;
		if (gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, top + 0.3f), across * wayOver, ents, WALK_GEOM, &air, 1, &pSkip, pSkip ? 1 : 0)
			|| gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, top + 1.9f), across * wayOver, ents, WALK_GEOM, &air, 1, &pSkip, pSkip ? 1 : 0))
			return false;
		height = top;
		thick = through;
		faceDist = low.dist;
		return true;
	}

	// something to jump up onto right ahead, too high to step onto, low
	// enough for a strength jump, room to stand on it: how high (0: none)
	float LedgeAhead(CPlayer* pMe, const Vec3& pos, const Vec3& dir, bool* pTerrain)
	{
		IPhysicalEntity* pSkip = pMe->GetEntity()->GetPhysics();
		const int ents = ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid;
		ray_hit hit;
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 0.6f), dir * 1.2f, ents, WALK_GEOM, &hit, 1, &pSkip, pSkip ? 1 : 0))
			return 0.0f;
		// (a slope it walks up is no ledge: up it it jumped and fell back three
		// times, at the top of the bank by the bridge, 2026-10-23)
		if (hit.n.z > 0.77f)
			return 0.0f;
		// (a vehicle is no ledge: walking up to the host seated in a car it
		// took the car's top for one and switched the suit to strength for
		// the jump, then got in that way; a jump at a boat pushes it - the
		// user's game of 2026-10-25)
		IVehicleSystem* pVehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
		auto vehicleHit = [pVehicles](const ray_hit& h) -> bool
		{
			IEntity* pHit = h.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(h.pCollider) : 0;
			return pHit && pVehicles && pVehicles->GetVehicle(pHit->GetId());
		};
		if (vehicleHit(hit))
			return 0.0f;
		if (pTerrain)
			*pTerrain = hit.bTerrain != 0;
		const Vec3 over = pos + dir * (hit.dist + 0.6f);
		ray_hit top;
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(over + Vec3(0, 0, 3.6f), Vec3(0, 0, -3.6f), ents, WALK_GEOM, &top, 1, &pSkip, pSkip ? 1 : 0))
			return 0.0f;
		if (vehicleHit(top))
			return 0.0f;
		const float h = top.pt.z - pos.z;
		if (h < 0.9f || h > 2.8f)
			return 0.0f;
		ray_hit head;
		if (gEnv->pPhysicalWorld->RayWorldIntersection(top.pt + Vec3(0, 0, 0.1f), Vec3(0, 0, 1.9f), ents, WALK_GEOM, &head, 1, &pSkip, pSkip ? 1 : 0))
			return 0.0f;
		return h;
	}

	// down low it would lose sight of him (a low wall before it: crouched
	// behind it the nest's gunner was out of sight, no shot for a minute;
	// 2026-10-21)
	bool CrouchHidesHim(CPlayer* pMe, IActor* pEnemy)
	{
		const Vec3 eye = EyePos(pMe);
		const float above = eye.z - pMe->GetEntity()->GetWorldPos().z;
		const bool crouched = above < 1.3f;
		const Vec3 standing = crouched ? eye + Vec3(0, 0, 1.6f - above) : eye;
		const Vec3 low = crouched ? eye : eye - Vec3(0, 0, max(0.0f, above - 1.0f));
		const Vec3 aim = AimPoint(pEnemy->GetEntity());
		return Visible(pMe, standing, pEnemy->GetEntity(), aim) && !Visible(pMe, low, pEnemy->GetEntity(), aim);
	}

	// standing its ground in a fight: side steps now and then, crouched in
	// between (a harder target than one standing still)
	void Dodge(const Vec3& pos, IActor* pEnemy)
	{
		if (s_ctl.moveDir.GetLengthSquared() > 0.01f)
			return;    // on its way somewhere anyway
		const float now = Now();
		// (a small target far off: still for the sights, a side step put
		// them down every time; crouched unless that hides him)
		CPlayer* pSelf = LocalPlayer();
		const bool crouchHides = pSelf && CrouchHidesHim(pSelf, pEnemy);
		if (now - s_bot.smallFarAt < 0.5f)
		{
			s_ctl.crouch = !crouchHides;
			return;
		}
		if (now >= s_bot.dodgeUntil)
		{
			if (s_bot.dodgeSide != 0.0f)
			{
				s_bot.dodgeSide = 0.0f;
				s_bot.dodgeUntil = now + 1.5f + cry_frand();
			}
			else
			{
				s_bot.dodgeSide = cry_frand() < 0.5f ? -1.0f : 1.0f;
				s_bot.dodgeUntil = now + 0.7f + cry_frand() * 0.7f;
			}
		}
		if (s_bot.dodgeSide != 0.0f)
		{
			Vec3 to = pEnemy->GetEntity()->GetWorldPos() - pos;
			to.z = 0;
			to.NormalizeSafe(Vec3(0, 1, 0));
			Vec3 side(to.y * s_bot.dodgeSide, -to.x * s_bot.dodgeSide, 0);
			CPlayer* pMe = LocalPlayer();
			// (nor a drop that side: up on a roof a step aside was the way down)
			auto sideFree = [&](const Vec3& s) -> bool
			{
				if (!ClearWay(pMe, pos, pos + s * 2.0f))
					return false;
				IPhysicalEntity* pPhys = pMe->GetEntity()->GetPhysics();
				if (pos.z - gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y) < 1.0f)
					return true;
				ray_hit ground;
				return gEnv->pPhysicalWorld->RayWorldIntersection(pos + s * 2.0f + Vec3(0, 0, 1.0f), Vec3(0, 0, -1.7f), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
					WALK_GEOM, &ground, 1, &pPhys, pPhys ? 1 : 0) > 0;
			};
			if (pMe && !sideFree(side))
			{
				// a wall that side: the other one, or down low
				side = -side;
				s_bot.dodgeSide = -s_bot.dodgeSide;
				if (!sideFree(side))
				{
					s_bot.dodgeSide = 0.0f;
					s_ctl.crouch = !crouchHides;
					return;
				}
			}
			s_ctl.moveDir = side;
		}
		else
			s_ctl.crouch = !crouchHides;
	}

	// where it aims now, the first thing hit is the enemy (or his vehicle):
	// no shots into a wall, a crate, a fence, a teammate
	// (aim: the point FightStep shoots at, his head when it sees it; the line
	// to his chest ran into a mounted gun's body while the head was free)
	// (pOffAim: set when nothing is between them but the look passes him by -
	// not a wall: turning to him, no "no line of fire" for that)
	bool LineOfFire(CPlayer* pMe, const Vec3& eye, IActor* pEnemy, const Vec3& aim, bool* pOffAim = 0)
	{
		if (pOffAim)
			*pOffAim = false;
		IPhysicalEntity* skip[2];
		int n = 0;
		if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (IItem* pItem = pMe->GetCurrentItem())
			if (IPhysicalEntity* p = pItem->GetEntity()->GetPhysics())
				skip[n++] = p;
		const Vec3 look = pMe->GetViewRotation().GetColumn1();
		const float range = aim.GetDistance(eye) + 2.0f;
		// (what its rounds fly through is no wall: a railing, a canvas; a
		// grate its eyes see through stops them)
		ray_hit hit;
		// (how far the aim point is off the look line)
		const float aimOff = (aim - eye).Cross(look.GetNormalizedSafe(Vec3(0, 1, 0))).GetLength();
		const bool eyeHit = FirstBlock(eye, look * range, ent_all, skip, n, hit, eT_Shoot);
		// nothing between them: the look's first block is past him (the ground
		// behind him, or nothing at all) while it passes him by a little. No
		// wall: the shot once the look is close to him, else it is still
		// turning to him. The look went 0.5-1 m by a strafing soldier's head
		// to the grass behind him: "the line of fire blocked 24.5 m off (of
		// 23)", and after 2 s of that it left the one soldier shooting it for
		// 8 s, 183 frames of a minute held - the duel test of 2026-11-04. On
		// foot only (one at a vehicle's gun: the line must reach him himself);
		// a teammate behind him: no shot
		bool pastHim = false;
		if (!pEnemy->GetLinkedVehicle() && !MountedGunOf(pEnemy) && (!eyeHit || (!HitIs(hit, pEnemy->GetEntity()) && hit.dist > aim.GetDistance(eye) - 0.3f)))
		{
			IEntity* pPast = eyeHit && hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
			IActor* pPastActor = pPast ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(pPast->GetId()) : 0;
			pastHim = !(pPastActor && pPastActor != pEnemy && !Hostile(pPastActor));
		}
		if (!eyeHit && !pastHim)
			return false;    // aimed at nothing (the enemy is not where it aims)
		IPhysicalEntity* pEnemyPhys = pEnemy->GetEntity()->GetPhysics();
		// where the bullet leaves (the gun, lower than the eyes): its line
		// must be free too. Up from a cover that hid a crouching head the
		// eyes saw him over its top, the gun did not: 16 bursts aimed right
		// at a soldier 21 m off, no hit, all into its own cover
		{
			IItem* pItem = pMe->GetCurrentItem();
			IWeapon* pWeapon = pItem ? pItem->GetIWeapon() : 0;
			IFireMode* pMode = pWeapon ? pWeapon->GetFireMode(pWeapon->GetCurrentFireMode()) : 0;
			if (pMode)
			{
				const Vec3 muzzle = pMode->GetFiringPos(aim);
				const Vec3 toAim = aim - muzzle;
				ray_hit gunHit;
				if (muzzle.GetDistance(eye) < 2.0f && toAim.GetLengthSquared() > 1.0f
					&& FirstBlock(muzzle, toAim, ent_all, skip, n, gunHit, eT_Shoot) && !HitIs(gunHit, pEnemy->GetEntity())
					&& gunHit.dist < toAim.GetLength() - 0.8f)
				{
					IEntity* pGunHit = gunHit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(gunHit.pCollider) : 0;
					IActor* pGunHitActor = pGunHit ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(pGunHit->GetId()) : 0;
					if (!(pGunHitActor && Hostile(pGunHitActor)))
					{
						static ICVar* pGunTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
						static float s_gunToldAt = 0.0f;
						if (pGunTrace && pGunTrace->GetIVal() && Now() - s_gunToldAt > 1.0f)
						{
							s_gunToldAt = Now();
							CryLogAlways("[CoopAgent] the gun's line at %s blocked %.1f m off (of %.0f) by %s (%s); the gun %.2f m below the eyes", pEnemy->GetEntity()->GetName(),
								gunHit.dist, toAim.GetLength(), pGunHit ? pGunHit->GetName() : "something static", SurfaceName(gunHit.surface_idx), eye.z - muzzle.z);
						}
						return false;
					}
				}
			}
		}
		if (pastHim)
		{
			// (his head or chest within 0.6 m of the look: the shot)
			if (aimOff < 0.6f)
				return true;
			if (pOffAim)
				*pOffAim = true;
			static ICVar* pAimTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
			static float s_aimToldAt = 0.0f;
			if (pAimTrace && pAimTrace->GetIVal() && Now() >= s_aimToldAt)
			{
				s_aimToldAt = Now() + 1.0f;
				CryLogAlways("[CoopAgent] at %s: nothing between them, the look %.2f m off him (its first block %s): still turning to him", pEnemy->GetEntity()->GetName(), aimOff,
					eyeHit ? string().Format("%.1f m off, he %.1f m", hit.dist, aim.GetDistance(eye)).c_str() : "none");
			}
			return false;
		}
		// (a vehicle shot to pieces close by in the line: never. It shot the
		// burning jeep 4 m from it, the jeep blew up and took it down, the
		// user's game of 2026-10-21)
		{
			IEntity* pFirst = hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
			IVehicle* pWreck = pFirst ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(pFirst->GetId()) : 0;
			if (pWreck && pWreck != pEnemy->GetLinkedVehicle() && !Wrecked(pWreck) && DamageOf(pWreck) > 0.25f
				&& pWreck->GetEntity()->GetWorldPos().GetDistance(eye) < 15.0f)
				return false;
		}
		if (HitIs(hit, pEnemy->GetEntity()))
			return true;
		// (his vehicle is no shot at him: at the truck's gunner 10 of 12 hits
		// went into the truck, its armor took them all. One at a vehicle's
		// gun only when the line reaches him himself: 0.8 m from his head is
		// the gun's shield and the cab; the same behind a mounted gun)
		if (pEnemy->GetLinkedVehicle() || MountedGunOf(pEnemy))
		{
			// testing (coop_test_shottrace 1): what the line meets before him
			static float s_gunnerBlockAt = 0.0f;
			static ICVar* pGunnerTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
			if (pGunnerTrace && pGunnerTrace->GetIVal() && Now() >= s_gunnerBlockAt)
			{
				s_gunnerBlockAt = Now() + 1.0f;
				IEntity* pMet = hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
				CryLogAlways("[CoopAgent] at %s behind his gun: the line meets %s at %.1f m, %.2f m from the aim point", pEnemy->GetEntity()->GetName(),
					pMet ? pMet->GetName() : "something static", hit.dist, hit.pt.GetDistance(aim));
			}
			return false;
		}
		// the hit is right at him (his weapon, a part of him)
		if (hit.pt.GetDistance(aim) < 0.8f)
			return true;
		// another enemy in the way: the shot hits an enemy all the same (in a
		// crowd of soldiers it held its fire for minutes, 2026-10-15)
		IEntity* pHit = hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
		IActor* pHitActor = pHit ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(pHit->GetId()) : 0;
		if (pHitActor && Hostile(pHitActor))
			return true;
		// testing (coop_test_shottrace 1): what is in the line of fire
		static float s_footBlockLogAt = 0.0f;
		static ICVar* pShotTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
		if (pShotTrace && pShotTrace->GetIVal() && Now() >= s_footBlockLogAt)
		{
			s_footBlockLogAt = Now() + 1.0f;
			CryLogAlways("[CoopAgent] on foot at %s, the line of fire blocked %.1f m off (of %.0f) by %s (%s), %.2f m from the aim point, the aim point %.2f m off the look line",
				pEnemy->GetEntity()->GetName(), hit.dist, aim.GetDistance(eye),
				pHit ? pHit->GetName() : hit.pCollider && hit.pCollider->GetType() == PE_STATIC ? "something static" : "terrain or nothing known",
				SurfaceName(hit.surface_idx), hit.pt.GetDistance(aim), aimOff);
		}
		return false;
	}

	// fighting from cover: to it, then up shooting a while, down a while
	// (FightStep aims and shoots first); false: no cover known
	bool FightFromCover(CPlayer* pMe, const Vec3& pos, IActor* pEnemy)
	{
		if (!s_bot.haveCover)
			return false;
		if (IVehicle* pWreck = CoverByWreck())
		{
			Event("its cover is by %s, shot half to pieces (%.2f): another one", pWreck->GetEntity()->GetName(), DamageOf(pWreck));
			s_bot.haveCover = false;
			s_bot.coverAskAt = Now() + 1.0f;
			return false;
		}
		// (no nearer to it for 5 s: another one. It went to and fro at the side
		// of the car it was to hide in for 20 s, the cover's life; the user's
		// game of 2026-10-26)
		{
			const float toCover = CoverLeft(pos);
			if (toCover < s_bot.coverBest - 0.3f || toCover <= 0.0f)
			{
				s_bot.coverBest = toCover;
				s_bot.coverBestAt = Now();
			}
			else if (Now() - s_bot.coverBestAt > 5.0f)
			{
				Event("cannot get to its cover (%.0f m, no nearer for 5 s): another one", toCover);
				BadCover(s_bot.cover);
				s_bot.haveCover = false;
				s_bot.coverAskAt = Now() + 1.0f;
				return false;
			}
		}
		// (cloaked it walks: a sprint took the energy in two seconds)
		if (!MoveTo(pMe, s_bot.cover, 0.8f, Dist2D(s_bot.cover, pos) > 4.0f && !s_bot.cloakEscape, false, ""))
		{
			s_bot.coverReachedAt = -1.0f;
			s_bot.doing.Format("to cover (%.0f m%s), fighting %s", Dist2D(s_bot.cover, pos), s_bot.cloakEscape ? ", cloaked" : "", pEnemy->GetEntity()->GetName());
			return true;
		}
		if (s_bot.coverReachedAt < 0.0f)
			s_bot.coverReachedAt = Now();
		const float now = Now();
		const Vec3 eye = EyePos(pMe);
		const bool seen = Visible(pMe, eye, pEnemy->GetEntity(), AimPoint(pEnemy->GetEntity()));
		int clip = -1, reserve = -1;
		IWeapon* pWeapon = CurrentWeapon(pMe, &clip, &reserve);
		const int clipSize = pWeapon && pWeapon->GetFireMode(pWeapon->GetCurrentFireMode()) ? pWeapon->GetFireMode(pWeapon->GetCurrentFireMode())->GetClipSize() : 0;
		const bool lowClip = clipSize > 0 && clip >= 0 && clip < clipSize * 3 / 10 && reserve > 0;
		if (s_bot.peekUp)
		{
			// up: standing, or leaning out round its cover's side, firing
			// short bursts at him (FightStep aims and fires); down again when
			// shot, the clip low, him out of sight a moment, or up long
			if (seen)
				s_bot.peekSeenAt = now;
			const bool shot = now - s_bot.hitAt < 0.3f && now - s_bot.peekSince > 0.2f;
			if (shot)
				++s_bot.peekHits;
			if (shot || lowClip || (now - s_bot.peekSeenAt > 0.7f && now - s_bot.peekSince > 0.7f) || now - s_bot.peekSince > 2.5f)
			{
				s_bot.peekUp = false;
				s_bot.peekSince = now;
				Fire(pMe, false);
			}
		}
		else
		{
			// down: crouched out of their sight (lying down where only that
			// hides it), a reload, then up again, a while after the last hit
			// (not up into the same fire)
			const bool lying = s_bot.coverProne || now < s_bot.proneUntil;
			s_ctl.crouch = !lying;
			s_ctl.prone = lying;
			if (lying)
				s_bot.proneSeconds += gEnv->pTimer->GetFrameTime();
			// (no shot down there, FightStep's press of this frame or not: let
			// to shoot from down where its line was free, it drew the crossfire
			// camp's soldiers onto it, 2 of 5 there against 6 of 6, 2026-10-24)
			Fire(pMe, false);
			if (lowClip && reserve > 0 && now > s_bot.reloadAt)
			{
				Press(pMe, g_pGame->Actions().reload, true);
				Press(pMe, g_pGame->Actions().reload, false);
				s_bot.reloadAt = now + 2.5f;
				++s_bot.hiddenReloads;
			}
			// shot even down there: no cover from it here (lying down first,
			// when that hides it from him)
			std::vector<IActor*> hitBy;
			if (now - s_bot.hitAt < 0.3f && now - s_bot.peekSince > 1.0f && !lying && now - s_bot.heavyHitAt > 1.0f
				&& (RecentShooters(0.5f, hitBy), !hitBy.empty()) && !GunWetLying(pos) && HiddenFrom(pMe, pos, 0.4f, hitBy))
			{
				s_bot.proneUntil = now + 6.0f;
				s_bot.peekSince = now;
				Event("shot in cover by %s: lies down there", hitBy[0]->GetEntity()->GetName());
			}
			else if (now - s_bot.hitAt < 0.3f && now - s_bot.peekSince > 1.0f)
			{
				s_bot.haveCover = false;
				s_bot.coverAskAt = 0.0f;
				// (a heavy gun through it: away out of its sight, cloaked if it
				// can, not across the open to the next cover in its fire: it
				// went down so at the bridge)
				if (now - s_bot.heavyHitAt < 1.0f)
				{
					s_bot.retreatNowAt = now;
					Event("shot in cover by a heavy gun: falls back out of its sight");
				}
				else
					Event("shot in cover: another one");
				BadCover(s_bot.cover, true);
			}
			const float down = now - s_bot.peekSince;
			if (down > 1.2f + cry_frand() * 0.6f && (now - s_bot.hitAt > 1.5f || down > 6.0f) && now > s_bot.reloadAt && !lowClip)
			{
				s_bot.peekUp = true;
				s_bot.peekSince = now;
				s_bot.peekSeenAt = now;
				++s_bot.peeks;
				if (s_bot.coverPeek == 1 || s_bot.coverPeek == 2)
					++s_bot.leanPeeks;
			}
		}
		if (s_bot.peekUp)
		{
			// leaning out where the cover's side gives a shot; else standing up
			if (s_bot.coverPeek == 1 || s_bot.coverPeek == 2)
			{
				s_ctl.lean = s_bot.coverPeek == 1 ? -1 : 1;
				s_ctl.crouch = false;
			}
		}
		s_bot.doing.Format("in cover (%s), fighting %s", s_bot.peekUp ? (s_ctl.lean ? (s_ctl.lean < 0 ? "leaning out left" : "leaning out right") : "up") : "down",
			pEnemy->GetEntity()->GetName());
		return true;
	}

	// the player's own vehicle the level seats him in with a story soldier at
	// its gun: the companion's seat in the coop (the user's wish, 2026-10-26: in
	// the tank he sat with a soldier and the companion ran after them). A table,
	// not a rule: other friendly crews are in the story's way, Strickland's
	// tank's gunner feeds a Logic:All. Nothing in these two levels refers to
	// these two but their boarding (tank Vehicle:Enter 2709 and AutoDisable 2713,
	// 2714; ascension Vehicle:Enter 114 and Enable 116). CoopGameRules.lua has the
	// vehicles too
	const char* CrewOf(IVehicle* pVehicle)
	{
		static const char* const s_crews[][2] = { { "AB1_player_start_tank", "AB1_player_start_tank_gunner" }, { "Player_VTOL", "AB1_Player_VTOL_Squad7" } };
		const char* name = pVehicle->GetEntity()->GetName();
		for (int i = 0; i < 2; ++i)
			if (!strcmp(name, s_crews[i][0]))
				return s_crews[i][1];
		return 0;
	}

	// that vehicle's gun can be the companion's: a seat empty, or the story's
	// soldier in one (a friend at the gun: not; it stood frozen on foot, asking
	// for a seat there is none of, the review)
	bool CrewSeatFor(IVehicle* pVehicle)
	{
		const char* crew = CrewOf(pVehicle);
		if (!crew)
			return false;
		for (unsigned int i = 1; i <= pVehicle->GetSeatCount(); ++i)
		{
			IVehicleSeat* pSeat = pVehicle->GetSeatById((TVehicleSeatId)i);
			if (!pSeat)
				continue;
			const EntityId passenger = pSeat->GetPassenger();
			if (!passenger)
				return true;
			IEntity* pPassenger = gEnv->pEntitySystem->GetEntity(passenger);
			if (pPassenger && !strcmp(pPassenger->GetName(), crew))
				return true;
		}
		return false;
	}

	// how the engine updates a vehicle in this game (for the traces): a client
	// updates its seats, gun and engine only while it counts as seen or near
	string VehicleUpdateInfo(IVehicle* pVehicle)
	{
		IGameObject* pGO = pVehicle->GetGameObject();
		IEntity* pEntity = pVehicle->GetEntity();
		string s;
		s.Format("entity active %d hidden %d policy %d, game object update %d visible %d distant %d slots %d %d %d",
			(int)pEntity->IsActive(), (int)pEntity->IsHidden(), (int)pEntity->GetUpdatePolicy(), pGO ? (int)pGO->ShouldUpdate() : -1,
			pGO ? (int)pGO->IsProbablyVisible() : -1, pGO ? (int)pGO->IsProbablyDistant() : -1,
			pGO ? (int)pGO->GetUpdateSlotEnables(pVehicle, 0) : -1, pGO ? (int)pGO->GetUpdateSlotEnables(pVehicle, 1) : -1,
			pGO ? (int)pGO->GetUpdateSlotEnables(pVehicle, 2) : -1);
		return s;
	}

	// the turret's yaw is turned by its rotate actions alone. CryAction keeps
	// a client gunner's turret where it pointed in the world
	// (CVehiclePartBase::UpdateRotation's world-space hold, worldSpace="1" on
	// the LTV's turret), reckoned against its parent's frame; for a car's
	// body that frame stayed in the companion's game where the car first
	// stood: each frame the gun turned on by all the car had turned since.
	// Not seen driving straight; once the host turned, the gun spun ever
	// faster and stayed spinning, 2.5 rad a frame with the car at rest, its
	// own turn 0.14 at most: never on an enemy, never a shot (the user's game
	// of 2026-10-17 on 0.11.39; the autotester's companion-gunner-weave-
	// continue). A yaw joint on the body: its worldSpace (a float at +0xB0 of
	// CVehiclePartBase, build 6156; yawSpeed at +0x88) off, every frame it
	// sits at a gun, fire at will or not; the aim turns against the car's own
	// turn instead. A yaw joint on a turning joint (a tank's machine gun on
	// its turret) keeps the hold: that frame is right, and the hold also
	// covers the main turret's swing (the review). Returns whether the yaw
	// keeps it. Nothing reads worldSpace again: coop_test_turret_hold 1 (as
	// CryAction does, for testing) has to be set before it first takes the gun
	bool TurretHoldOff(IVehicle* pVehicle)
	{
		static ICVar* pTurretHold = gEnv->pConsole->GetCVar("coop_test_turret_hold");
		bool held = false;
		for (int i = 0, n = pVehicle->GetPartCount(); i < n; ++i)
		{
			IVehiclePart* pPart = pVehicle->GetPart((unsigned int)i);
			if (!pPart || pPart->GetType() != IVehiclePart::eVPT_AnimatedJoint || *(float*)((char*)pPart + 0x88) == 0.0f)
				continue;
			IVehiclePart* pParent = pPart->GetParent();
			const bool onJoint = pParent && pParent->GetType() == IVehiclePart::eVPT_AnimatedJoint && *(float*)((char*)pParent + 0x88) != 0.0f;
			if (onJoint || (pTurretHold && pTurretHold->GetIVal()))
				held = held || *(float*)((char*)pPart + 0xB0) > 0.0f;
			else
				*(float*)((char*)pPart + 0xB0) = 0.0f;
		}
		return held;
	}

	// the vehicle's gun: its trigger
	void VehicleFire(CPlayer* pMe, IVehicle* pVehicle, bool on)
	{
		static bool s_held = false;
		if (on == s_held)
			return;
		s_held = on;
		pVehicle->OnAction(eVAI_Attack1, on ? eAAM_OnPress : eAAM_OnRelease, on ? 1.0f : 0.0f, pMe->GetEntityId());
		if (on)
			++s_bot.bursts;
	}

	// at a vehicle's gun: the turret follows the view, turned as with the
	// mouse (the vehicle's rotate actions; how much a unit turns it and which
	// way are found out as it goes), firing in bursts when on an enemy with
	// nothing else in the way. Which way a rotate action turns it is learnt
	// from how the view moved in the vehicle's own frame after the last one:
	// from the error alone a vehicle the host steered turned the view too, the
	// way was taken for wrong again and again and it never came onto anyone
	// (2026-10-15: "0 bursts fired, 102 turning to him", the error growing)
	void VehicleGunner(CPlayer* pMe, IVehicle* pVehicle)
	{
		static float s_signYaw = -1.0f, s_signPitch = -1.0f;
		static int s_voteYaw = 0, s_votePitch = 0;
		static float s_lastLocalYaw = 0.0f, s_lastLocalPitch = 0.0f, s_lastCmdYaw = 0.0f, s_lastCmdPitch = 0.0f;
		static EntityId s_gunVehicle = 0;
		const CCamera& cam = gEnv->pSystem->GetViewCamera();
		const Vec3 eye = cam.GetPosition();
		const Vec3 look = cam.GetViewdir().GetNormalizedSafe(Vec3(0, 1, 0));
		// the view in the vehicle's frame: what the rotate actions move
		const Vec3 local = Matrix33(pVehicle->GetEntity()->GetWorldTM()).GetInverted() * look;
		const float localYaw = Yaw(local), localPitch = Pitch(local);
		// (the car's own turn since the last frame, from its frame: the gun
		// turns along with it)
		static float s_lastCarYaw = 0.0f;
		const float carYaw = Yaw(pVehicle->GetEntity()->GetWorldTM().GetColumn1());
		float carTurn = Wrap(carYaw - s_lastCarYaw);
		s_lastCarYaw = carYaw;
		// (back at the gun after a while: the car's turn and the last action
		// are of then)
		static float s_gunAt = -100.0f;
		if (Now() - s_gunAt > 0.3f)
		{
			carTurn = 0.0f;
			s_lastCmdYaw = s_lastCmdPitch = 0.0f;
		}
		s_gunAt = Now();
		if (pVehicle->GetEntityId() != s_gunVehicle)
		{
			s_gunVehicle = pVehicle->GetEntityId();
			s_voteYaw = s_votePitch = 0;
			s_lastCmdYaw = s_lastCmdPitch = 0.0f;
			// (CryAction's rotate turret turns against the action's value,
			// both ways: from there, a gun learnt wrong in one car keeps it no
			// longer)
			s_signYaw = s_signPitch = -1.0f;
			carTurn = 0.0f;
		}
		else
		{
			// the last rotate action moved the view this way: that is the way
			// it turns (a few in a row decide, so a bump of the vehicle does not)
			const float dYaw = Wrap(localYaw - s_lastLocalYaw), dPitch = localPitch - s_lastLocalPitch;
			if (fabsf(s_lastCmdYaw) > 1.0f && fabsf(dYaw) > 0.001f)
			{
				s_voteYaw = clamp_tpl(s_voteYaw + (dYaw * s_lastCmdYaw > 0.0f ? 1 : -1), -4, 4);
				if (s_voteYaw >= 3 || s_voteYaw <= -3)
					s_signYaw = s_voteYaw > 0 ? 1.0f : -1.0f;
			}
			if (fabsf(s_lastCmdPitch) > 1.0f && fabsf(dPitch) > 0.001f)
			{
				s_votePitch = clamp_tpl(s_votePitch + (dPitch * s_lastCmdPitch > 0.0f ? 1 : -1), -4, 4);
				if (s_votePitch >= 3 || s_votePitch <= -3)
					s_signPitch = s_votePitch > 0 ? 1.0f : -1.0f;
			}
		}
		// testing (coop_test_guntrace 1): each frame, what it told the turret
		// and how the view moved in the vehicle's frame
		static ICVar* pGunTrace = gEnv->pConsole->GetCVar("coop_test_guntrace");
		if (pGunTrace && pGunTrace->GetIVal())
		{
			pe_status_dynamics dyn;
			IPhysicalEntity* pPhys = pVehicle->GetEntity()->GetPhysics();
			const float wz = pPhys && pPhys->GetStatus(&dyn) ? dyn.w.z : 0.0f;
			CryLogAlways("[CoopGun] cmd %.1f %.1f -> local d %.4f %.4f, local %.3f %.3f, world %.3f, car w %.2f, dt %.3f, votes %d %d",
				s_lastCmdYaw, s_lastCmdPitch, Wrap(localYaw - s_lastLocalYaw), localPitch - s_lastLocalPitch, localYaw, localPitch, Yaw(look), wz,
				gEnv->pTimer->GetFrameTime(), s_voteYaw, s_votePitch);
		}
		s_lastLocalYaw = localYaw;
		s_lastLocalPitch = localPitch;
		s_lastCmdYaw = s_lastCmdPitch = 0.0f;
		// the vehicle updates every frame while it is at the gun: a copy of
		// the car that slept left its turret where it was, whatever the
		// rotate actions said (coop_test_gun_awake 0: not, for testing)
		static ICVar* pGunAwake = gEnv->pConsole->GetCVar("coop_test_gun_awake");
		if (!pGunAwake || pGunAwake->GetIVal())
			pVehicle->NeedsUpdate();
		// (CryAction's world hold of the turret's yaw off where it spins the
		// gun: TurretHoldOff)
		const bool yawHeld = TurretHoldOff(pVehicle);
		EntityId enemy = PickEnemy(pMe, eye, 150.0f);
		IActor* pEnemy = ActorOf(enemy);
		if (enemy != s_bot.enemy)
		{
			if (enemy && enemy != s_bot.lastFought)
				Event("fighting %s from %s's gun", NameOf(enemy), pVehicle->GetEntity()->GetName());
			if (enemy)
				s_bot.lastFought = enemy;
			s_bot.enemy = enemy;
		}
		if (!pEnemy)
		{
			VehicleFire(pMe, pVehicle, false);
			s_bot.doing.Format("at the gun of %s", pVehicle->GetEntity()->GetName());
			// (why none: the nearest enemy and what is between, once a second)
			static float s_noneAt = 0.0f;
			static bool s_noneFar = false;
			if (Now() >= s_noneAt)
			{
				s_noneAt = Now() + 5.0f;
				IActor* pNear = 0;
				float nearD = 150.0f;
				int hostile = 0;
				float nearestAny = 1e9f;
				IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
				while (IActor* pActor = it->Next())
					if (Hostile(pActor))
					{
						++hostile;
						nearestAny = min(nearestAny, AimPoint(pActor->GetEntity()).GetDistance(eye));
						const float d = AimPoint(pActor->GetEntity()).GetDistance(eye);
						if (d < nearD)
						{
							nearD = d;
							pNear = pActor;
						}
					}
				// (once, and again when the car moved 20 m or 30 s passed: a
				// copy of the car that stayed behind showed in nothing else)
				static Vec3 s_noneCarAt(ZERO);
				static float s_noneSaidAt = -100.0f;
				const Vec3 carAt = pVehicle->GetEntity()->GetWorldPos();
				if (pNear)
					s_noneFar = false;
				else if (!s_noneFar || carAt.GetDistance(s_noneCarAt) > 20.0f || Now() - s_noneSaidAt > 30.0f)
				{
					s_noneFar = true;
					s_noneCarAt = carAt;
					s_noneSaidAt = Now();
					CryLogAlways("[CoopAgent] at the gun of %s, no enemy: %d hostile, the nearest %.0f m off; eye (%.1f %.1f %.1f), car (%.1f %.1f %.1f)",
						pVehicle->GetEntity()->GetName(), hostile, nearestAny, eye.x, eye.y, eye.z, carAt.x, carAt.y, carAt.z);
				}
				if (pNear)
				{
					const Vec3 to = AimPoint(pNear->GetEntity());
					IPhysicalEntity* skip[2];
					int n = 0;
					if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
						skip[n++] = p;
					if (IPhysicalEntity* p = pVehicle->GetEntity()->GetPhysics())
						skip[n++] = p;
					ray_hit hit;
					const bool blocked = FirstBlock(eye, to - eye, ent_all, skip, n, hit);
					IEntity* pHit = blocked && hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
					std::map<EntityId, float>::const_iterator noLine = s_noLineUntil.find(pNear->GetEntityId());
					CryLogAlways("[CoopAgent] at the gun of %s, no enemy: the nearest, %s, %.0f m off%s; the view to him %s %.1f m off by %s; eye (%.1f %.1f %.1f), car (%.1f %.1f %.1f)",
						pVehicle->GetEntity()->GetName(), pNear->GetEntity()->GetName(), nearD,
						noLine != s_noLineUntil.end() && Now() < noLine->second ? " (skipped a while: no line of fire)" : "",
						blocked ? "blocked" : "clear,", blocked ? hit.dist : 0.0f,
						pHit ? pHit->GetName() : blocked ? (hit.pCollider && hit.pCollider->GetType() == PE_STATIC ? "something static" : "terrain or nothing known") : "-",
						eye.x, eye.y, eye.z, pVehicle->GetEntity()->GetWorldPos().x, pVehicle->GetEntity()->GetWorldPos().y, pVehicle->GetEntity()->GetWorldPos().z);
				}
			}
			return;
		}
		Vec3 aim = AimPoint(pEnemy->GetEntity());
		if (pEnemy->GetLinkedVehicle() || MountedGunOf(pEnemy))
		{
			Vec3 reach;
			if (ShotPoint(pMe, eye, pEnemy, reach))
				aim = reach;
		}
		const Vec3 want = (aim - eye).GetNormalizedSafe(look);
		const float yawErr = Wrap(Yaw(want) - Yaw(look));
		const float pitchErr = Pitch(want) - Pitch(look);
		static float s_traceAt = 0.0f;
		static int s_traceFrames = 0;
		++s_traceFrames;
		if (Now() >= s_traceAt)
		{
			s_traceAt = Now() + 1.0f;
			// (the gun itself, besides the view: the view comes from the camera)
			Vec3 gun(ZERO);
			if (IEntity* pGun = gEnv->pEntitySystem->GetEntity(pVehicle->GetCurrentWeaponId(pMe->GetEntityId())))
				gun = pGun->GetWorldTM().GetColumn1().GetNormalizedSafe(Vec3(ZERO));
			const Vec3 at = pVehicle->GetEntity()->GetWorldPos();
			IVehicleSeat* pSeat = pVehicle->GetSeatForPassenger(pMe->GetEntityId());
			CryLogAlways("[CoopAgent] gun aim at %s: yaw off %.3f pitch off %.3f (signs %.0f %.0f, votes %d %d), view (%.2f %.2f %.2f), gun (%.2f %.2f %.2f), eye (%.1f %.1f %.1f), car (%.1f %.1f %.1f), %d frames%s, seat state %d",
				pEnemy->GetEntity()->GetName(), yawErr, pitchErr, s_signYaw, s_signPitch, s_voteYaw, s_votePitch, look.x, look.y, look.z,
				gun.x, gun.y, gun.z, eye.x, eye.y, eye.z, at.x, at.y, at.z, s_traceFrames, pVehicle->IsDestroyed() ? ", DESTROYED" : "",
				pSeat ? pSeat->GetCurrentTransition() : -1);
			s_traceFrames = 0;
		}
		// proportional, and what it kept being off added up: while the host
		// steers (the vehicle turning all the time) the turret has to turn
		// all the time too, and the error alone left it a steady 0.09 off at
		// 20 degrees a second, more than it fires at. A new enemy starts it
		// afresh; it shrinks when the error changes side (no overshooting)
		static float s_sumYaw = 0.0f, s_sumPitch = 0.0f;
		static EntityId s_sumEnemy = 0;
		if (s_sumEnemy != enemy)
		{
			s_sumEnemy = enemy;
			s_sumYaw = s_sumPitch = 0.0f;
		}
		// (what a rotate action means, from CryAction.dll: its value is the
		// turn of this one frame, 1 = 0.002 rad, up to the part's yaw/pitch
		// speed (75/70 on an LTV); 25 turned the gun 0.05 rad a frame, 46
		// degrees a second at the companion's 16 frames: behind a car the host
		// drove past the enemy, 0.2-0.3 off all the time, the user's game of
		// 2026-10-16. Now half the error a frame, up to the turret's speed)
		const float dt = clamp_tpl(gEnv->pTimer->GetFrameTime(), 0.0f, 0.2f);
		const float gain = 0.5f / 0.002f, sumGain = 150.0f, maxCmd = 70.0f;
		if (s_sumYaw * yawErr < 0.0f)
			s_sumYaw *= 0.5f;
		if (s_sumPitch * pitchErr < 0.0f)
			s_sumPitch *= 0.5f;
		s_sumYaw = clamp_tpl(s_sumYaw + yawErr * dt, -maxCmd / sumGain, maxCmd / sumGain);
		s_sumPitch = clamp_tpl(s_sumPitch + pitchErr * dt, -maxCmd / sumGain, maxCmd / sumGain);
		// (and against the car's turn: with the turret's world hold off the gun
		// turns with the car, which the host steers; as much again next frame.
		// Not where the yaw keeps its hold: it turns against it already)
		const float carFeed = !yawHeld && fabsf(carTurn) < 0.3f ? carTurn / 0.002f : 0.0f;
		if (fabsf(yawErr) > 0.005f || fabsf(s_sumYaw) > 0.01f || fabsf(carFeed) > 0.25f)
		{
			s_lastCmdYaw = s_signYaw * clamp_tpl(yawErr * gain + s_sumYaw * sumGain - carFeed, -maxCmd, maxCmd);
			pVehicle->OnAction(eVAI_RotateYaw, eAAM_OnPress, s_lastCmdYaw, pMe->GetEntityId());
		}
		if (fabsf(pitchErr) > 0.005f || fabsf(s_sumPitch) > 0.01f)
		{
			s_lastCmdPitch = s_signPitch * clamp_tpl(pitchErr * gain + s_sumPitch * sumGain, -maxCmd, maxCmd);
			pVehicle->OnAction(eVAI_RotatePitch, eAAM_OnPress, s_lastCmdPitch, pMe->GetEntityId());
		}
		// on target, seen, nothing else in the way (its own vehicle aside). The
		// line of fire straight at him: on target the gun points there, and the
		// view a little off (it always is, a few hundredths) ran into the corner
		// of a house half way at 140 m: the shot was always held, the enemy kept
		// (2026-10-15). Still blocked for 2 s: another enemy for a while
		static float s_blockedSince = -1.0f;
		static float s_blockedLastAt = -100.0f;   // the last blocked look at him
		static EntityId s_blockedEnemy = 0;
		const bool onTarget = fabsf(yawErr) + fabsf(pitchErr) < 0.05f;
		bool clear = false;
		if (onTarget)
		{
			IPhysicalEntity* skip[2];
			int n = 0;
			if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
				skip[n++] = p;
			if (IPhysicalEntity* p = pVehicle->GetEntity()->GetPhysics())
				skip[n++] = p;
			ray_hit hit;
			clear = true;
			if (FirstBlock(eye, (aim - eye).GetNormalizedSafe(look) * (aim.GetDistance(eye) + 2.0f), ent_all, skip, n, hit))
			{
				// (one behind a mounted gun: only a ray that reaches him, the
				// gun's body is within a metre of his head)
				clear = HitIs(hit, pEnemy->GetEntity()) || (hit.pt.GetDistance(aim) < 1.0f && !MountedGunOf(pEnemy));
				if (IVehicle* pTheirs = pEnemy->GetLinkedVehicle())
					clear = clear || hit.pCollider == pTheirs->GetEntity()->GetPhysics();
				// (the ground behind him, the ray goes 2 m past: no block; the
				// ground before him: a hill, at once another enemy - the user's
				// game of 2026-10-25, a minute of bursts into the hill)
				const float aimDist = aim.GetDistance(eye);
				clear = clear || hit.dist >= aimDist - 0.5f;
				if (!clear && hit.bTerrain && hit.dist < aimDist - 3.0f)
				{
					s_noLineUntil[enemy] = Now() + 8.0f;
					Event("%s is behind the ground from %s's gun: another enemy", pEnemy->GetEntity()->GetName(), pVehicle->GetEntity()->GetName());
				}
				// testing (coop_test_shottrace 1): what is in the line of fire
				static float s_blockAt = 0.0f;
				static ICVar* pShotTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
				if (!clear && pShotTrace && pShotTrace->GetIVal() && Now() >= s_blockAt)
				{
					s_blockAt = Now() + 1.0f;
					IEntity* pHit = hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
					CryLogAlways("[CoopAgent] gun on %s, the line of fire blocked %.1f m off (of %.0f) by %s", pEnemy->GetEntity()->GetName(), hit.dist,
						aim.GetDistance(eye), pHit ? pHit->GetName() : hit.pCollider && hit.pCollider->GetType() == PE_STATIC ? "something static" : "terrain or nothing known");
				}
			}
			if (!clear)
			{
				++s_bot.heldFire;
				// (blocked for 2 s while on and about him: the aim leaves him and
				// comes back all the time, a moment off him is no clear shot; a
				// second without a blocked look starts it again)
				if (s_blockedEnemy != enemy || s_blockedSince < 0.0f || Now() - s_blockedLastAt > 1.0f)
				{
					s_blockedEnemy = enemy;
					s_blockedSince = Now();
				}
				else if (Now() - s_blockedSince > 2.0f)
				{
					s_noLineUntil[enemy] = Now() + 8.0f;
					s_blockedSince = -1.0f;
					Event("no line of fire from %s's gun at %s: another enemy", pVehicle->GetEntity()->GetName(), pEnemy->GetEntity()->GetName());
				}
				s_blockedLastAt = Now();
			}
			else
				s_blockedSince = -1.0f;
		}
		else
			++s_bot.turning;
		// a gun that does not come round to him: another enemy for a while
		// (beyond what the turret reaches, -18 degrees down on an LTV; or a
		// turret that does not turn): it hung on one for good before
		static Vec3 s_stallLook(ZERO);
		static float s_stallSince = -1.0f, s_stallCheckAt = 0.0f;
		static EntityId s_stallEnemy = 0;
		if (onTarget || fabsf(yawErr) + fabsf(pitchErr) < 0.3f || s_stallEnemy != enemy)
		{
			s_stallEnemy = enemy;
			s_stallSince = -1.0f;
			s_stallLook = look;
			s_stallCheckAt = Now() + 1.0f;
		}
		else if (Now() >= s_stallCheckAt)
		{
			const bool turned = s_stallLook.Dot(look) < cosf(0.035f);
			s_stallLook = look;
			s_stallCheckAt = Now() + 1.0f;
			if (turned)
				s_stallSince = -1.0f;
			else if (s_stallSince < 0.0f)
				s_stallSince = Now() - 1.0f;
			else if (Now() - s_stallSince >= 3.0f)
			{
				s_noLineUntil[enemy] = Now() + 6.0f;
				s_stallSince = -1.0f;
				Event("the gun of %s does not come round to %s (%.2f off): another enemy", pVehicle->GetEntity()->GetName(),
					pEnemy->GetEntity()->GetName(), fabsf(yawErr) + fabsf(pitchErr));
			}
		}
		// bursts
		const float now = Now();
		if (clear && now >= s_bot.pauseUntil && now < s_bot.burstUntil)
		{
			// testing (coop_test_shottrace 1): at each burst, where its own
			// gun's barrel points against the line to whom it shoots (the
			// server compares its copy of the gun with the shots)
			static float s_gunTraceAt = 0.0f;
			static ICVar* pGunShotTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
			if (pGunShotTrace && pGunShotTrace->GetIVal() && now >= s_gunTraceAt)
			{
				s_gunTraceAt = now + 1.0f;
				Vec3 barrel(ZERO);
				for (int i = 0, n = pVehicle->GetPartCount(); i < n; ++i)
					if (IVehiclePart* pPart = pVehicle->GetPart((unsigned int)i))
						if (pPart->GetType() == IVehiclePart::eVPT_AnimatedJoint
							&& (*(const float*)((const char*)pPart + 0x88) != 0.0f || *(const float*)((const char*)pPart + 0x98) != 0.0f))
							if (IVehicleSeat* pSeat = *(IVehicleSeat**)((char*)pPart + 0x6c))
								if (pSeat->GetPassenger(true) == pMe->GetEntityId())
									barrel = pPart->GetWorldTM().GetColumn1();
				const Vec3 line = (aim - eye).GetNormalizedSafe(look);
				if (barrel.GetLengthSquared() > 0.5f)
					CryLogAlways("[CoopAgent] gun burst at %s: its barrel %.0f deg off the line to him (barrel yaw %.0f pitch %.0f, line yaw %.0f pitch %.0f, view yaw %.0f pitch %.0f)",
						pEnemy->GetEntity()->GetName(), RAD2DEG(acosf(clamp_tpl(barrel.GetNormalized().Dot(line), -1.0f, 1.0f))),
						RAD2DEG(Yaw(barrel)), RAD2DEG(Pitch(barrel)), RAD2DEG(Yaw(line)), RAD2DEG(Pitch(line)), RAD2DEG(Yaw(look)), RAD2DEG(Pitch(look)));
			}
			VehicleFire(pMe, pVehicle, true);
		}
		else
		{
			VehicleFire(pMe, pVehicle, false);
			if (now >= s_bot.burstUntil)
			{
				s_bot.pauseUntil = now + 0.2f + cry_frand() * 0.3f;
				s_bot.burstUntil = s_bot.pauseUntil + 0.5f + cry_frand() * 0.6f;
			}
		}
		s_bot.doing.Format("at the gun of %s, fighting %s (%.0f m)", pVehicle->GetEntity()->GetName(), pEnemy->GetEntity()->GetName(), aim.GetDistance(eye));
	}

	// one step of a fight with an enemy: turn to it, the weapon ready, fire
	// in bursts when on target, seen, and nothing else in the line of fire
	// the one FightStep aimed at last, and when (the hit marker is his)
	EntityId s_aimedAt = 0;
	float s_aimedAtTime = -100.0f;

	void FightStep(CPlayer* pMe, const Vec3& eye, IActor* pEnemy)
	{
		s_aimedAt = pEnemy->GetEntityId();
		s_aimedAtTime = Now();
		Vec3 aim = AimPoint(pEnemy->GetEntity());
		// the head, when it sees it, within 35 m or in the sights (no spread
		// there): a body hit takes 52-60 of a soldier's 180, a head hit kills
		// (3900), and a round that goes low still finds the chest. At the
		// chest it hit 5 times a fight and killed one in two fights
		{
			IItem* pSightItem = pMe->GetCurrentItem();
			IWeapon* pSights = pSightItem ? pSightItem->GetIWeapon() : 0;
			const bool inSights = pSights && pSights->IsZoomed() && !pSights->IsZooming();
			if ((inSights || aim.GetDistance(eye) < 35.0f) && !pEnemy->GetLinkedVehicle())
			{
				const Vec3 head = HeadPoint(pEnemy->GetEntity());
				if (head.z > aim.z && Visible(pMe, eye, pEnemy->GetEntity(), head))
					aim = head;
			}
		}
		// (one behind a mounted gun or at a vehicle's gun: the part of him a
		// ray reaches, his head often behind the gun's body)
		if (pEnemy->GetLinkedVehicle() || MountedGunOf(pEnemy))
		{
			Vec3 reach, muzzle(ZERO);
			IItem* pGunItem = pMe->GetCurrentItem();
			IWeapon* pGun = pGunItem ? pGunItem->GetIWeapon() : 0;
			IFireMode* pGunMode = pGun ? pGun->GetFireMode(pGun->GetCurrentFireMode()) : 0;
			if (pGunMode)
				muzzle = pGunMode->GetFiringPos(aim);
			const bool haveMuzzle = pGunMode && muzzle.GetDistance(eye) < 2.0f;
			if (ShotPoint(pMe, eye, pEnemy, reach, haveMuzzle ? &muzzle : 0))
				aim = reach;
			else
			{
				static ICVar* pReachTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
				static float s_reachToldAt = 0.0f;
				if (pReachTrace && pReachTrace->GetIVal() && Now() >= s_reachToldAt)
				{
					s_reachToldAt = Now() + 1.0f;
					CryLogAlways("[CoopAgent] at %s behind his gun: no part of him a line from the eyes%s reaches", pEnemy->GetEntity()->GetName(),
						haveMuzzle ? " and the gun" : "");
				}
			}
		}
		const bool seen = Visible(pMe, eye, pEnemy->GetEntity(), aim);
		// a small target far off (a gunner behind his mounted gun's shield,
		// one at a vehicle's gun: a head and shoulders): crouched still, in
		// the sights, a shot only with the spread small. At 44 m a rifle's
		// 2 degrees of spread is more than a metre: 3 bursts at the nest's
		// gunner, no hit (2026-10-21)
		const bool smallFar = (pEnemy->GetLinkedVehicle() || MountedGunOf(pEnemy)) && aim.GetDistance(eye) > 20.0f;
		if (smallFar)
			s_bot.smallFarAt = Now();
		LookAt(eye, aim, 5.0f);
		s_ctl.lookAim = true;
		if (seen)
			s_walk.aimSeenAt = Now();
		float yaw, pitch;
		ViewAngles(pMe, yaw, pitch);
		const float off = fabsf(Wrap(s_ctl.yaw - yaw)) + fabsf(s_ctl.pitch - pitch);
		int clip = -1, reserve = -1;
		IWeapon* pWeapon = CurrentWeapon(pMe, &clip, &reserve);
		IItem* pCurrent = pMe->GetCurrentItem();
		const bool fightsWithIt = pWeapon && pCurrent && WeaponRank(pCurrent->GetEntity()->GetClass()->GetName()) > 0;
		// (the line of fire once, when it would shoot: aimed, seen, a round in)
		bool offAim = false;
		const bool lineFree = !(seen && off < 0.06f && clip != 0) || LineOfFire(pMe, eye, pEnemy, aim, &offAim);
		if (!fightsWithIt)
		{
			// fists, nothing, a tool: the best weapon it has
			Fire(pMe, false);
			ChooseWeapon(pMe, true);
		}
		else if (pMe->GetNanoSuit() && ((pMe->GetNanoSuit()->GetMode() == NANOMODE_CLOAK && s_bot.cloakEscape && aim.GetDistance(eye) > 2.2f)
			|| Now() - s_bot.uncloakAt < 0.35f))
		{
			// cloaked: no shot (a shot from the cloak takes all the energy and
			// shows it); one close enough to have to be shot ends the cloak
			// first (SuitStep: armor, then the shots)
			Fire(pMe, false);
			if (seen && aim.GetDistance(eye) < 6.0f && s_bot.cloakEscape)
			{
				s_bot.cloakEscape = false;
				CryLogAlways("[CoopAgent] the cloaked move is over (%s %.0f m off: shoots him)", pEnemy->GetEntity()->GetName(), aim.GetDistance(eye));
			}
		}
		else if (seen && aim.GetDistance(eye) < 2.2f && Now() >= s_bot.meleeAt)
		{
			// right next to it: a blow (with strength's force when it can; the
			// mode first, the server takes it a moment later)
			Fire(pMe, false);
			CNanoSuit* pSuit = pMe->GetNanoSuit();
			if (pSuit && pSuit->GetMode() != NANOMODE_STRENGTH && pSuit->GetSuitEnergy() >= 40.0f && Now() >= s_bot.meleeWantUntil)
				s_bot.meleeWantUntil = Now() + 1.2f;
			else if (!pSuit || pSuit->GetMode() == NANOMODE_STRENGTH || pSuit->GetSuitEnergy() < 40.0f || Now() - (s_bot.meleeWantUntil - 1.2f) > 0.5f)
			{
				Press(pMe, g_pGame->Actions().special, true);
				Press(pMe, g_pGame->Actions().special, false);
				s_bot.meleeAt = Now() + 1.2f;
				// (strength only for the blow: a shot in strength costs energy)
				s_bot.meleeWantUntil = Now() + 0.4f;
				Event("a blow at %s right next to it", pEnemy->GetEntity()->GetName());
			}
		}
		else if (clip == 0 && Now() > s_bot.reloadAt)
		{
			Fire(pMe, false);
			if (reserve > 0)
			{
				Press(pMe, g_pGame->Actions().reload, true);
				Press(pMe, g_pGame->Actions().reload, false);
				s_bot.reloadAt = Now() + 2.5f;
			}
			else
				ChooseWeapon(pMe, true);    // none left for it: another weapon
		}
		else if (!seen && clip != 0)
		{
			Fire(pMe, false);
			++s_bot.unseen;
		}
		else if (off >= 0.06f && clip != 0)
		{
			Fire(pMe, false);
			++s_bot.turning;
		}
		else if (!lineFree && offAim)
		{
			// nothing between them, the look still a little off him: turning
			Fire(pMe, false);
			++s_bot.turning;
		}
		else if (!lineFree)
		{
			// something else in the way (a wall, a crate, a fence): no shot;
			// for 2 s: another enemy (or none: then it does what it would
			// without one, a revive say), this one a while later again
			Fire(pMe, false);
			++s_bot.heldFire;
			// (blocked looks at him without a second's gap: two blocked frames
			// 2 s apart with him out of sight between are no blocked line)
			const EntityId id = pEnemy->GetEntityId();
			if (s_footBlockedEnemy != id || s_footBlockedSince < 0.0f || Now() - s_footBlockedLastAt > 1.0f)
			{
				s_footBlockedEnemy = id;
				s_footBlockedSince = Now();
			}
			else if (Now() - s_footBlockedSince > 2.0f)
			{
				s_footNoLineUntil[id] = Now() + 8.0f;
				s_footBlockedSince = -1.0f;
				Event("no line of fire at %s: another enemy", pEnemy->GetEntity()->GetName());
				// (and a place with a shot at him, round what covers him: behind
				// their truck the soldiers were out of its line the whole fight,
				// it shot once in two minutes)
				if (!s_bot.retreating)
				{
					s_bot.haveCover = false;
					s_bot.coverAskAt = 0.0f;
					AskCover(pEnemy, true, true);
				}
			}
			s_footBlockedLastAt = Now();
		}
		else if (seen && off < 0.06f && clip != 0 && pWeapon->IsZooming())
			Fire(pMe, false);    // (the sights going up or down: no shot then)
		else if (seen && off < 0.06f && clip != 0)
		{
			s_footBlockedSince = -1.0f;
			// short bursts with a pause between (the spread grows each shot
			// and shrinks in the pause: long bursts were sprayed at 25 m);
			// shorter still far off
			const float now = Now();
			const float range = aim.GetDistance(eye);
			// (not a burst while the spread is wide, moving or just landed:
			// 7-9 degrees at 30-60 m, every round wide of him; a moment later)
			IFireMode* pSpreadMode = pWeapon->GetFireMode(pWeapon->GetCurrentFireMode());
			// (a burst begins when the key is up for the weapon and no step of
			// this think pressed it yet: an earlier step's letting go is no
			// new burst, it goes on)
			const bool wide = !s_firePressed && !s_bot.attackHeld && range > 10.0f && pSpreadMode && pSpreadMode->GetSpread() > (smallFar ? 0.8f : 3.0f);
			if (wide && now >= s_bot.pauseUntil && now < s_bot.burstUntil)
			{
				const float len = s_bot.burstUntil - s_bot.pauseUntil;
				s_bot.pauseUntil = now + 0.1f;
				s_bot.burstUntil = s_bot.pauseUntil + len;
				s_bot.spreadHeldAt = now;
				Fire(pMe, false);
			}
			else if (now >= s_bot.pauseUntil && now < s_bot.burstUntil)
			{
				if (!s_firePressed && !s_bot.attackHeld)
				{
					// (counted and told once the key goes down for the weapon,
					// ApplyFire: a later step of this think may let go again)
					s_burstPending = true;
					s_burstTrace.clear();
					// testing (coop_test_shottrace 1): at what each burst goes and
					// what the aim meets first (the truck took most of its shots)
					static ICVar* pBurstTrace = gEnv->pConsole->GetCVar("coop_test_shottrace");
					if (pBurstTrace && pBurstTrace->GetIVal())
					{
						IPhysicalEntity* skip[2];
						int n = 0;
						if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
							skip[n++] = p;
						if (IItem* pItem = pMe->GetCurrentItem())
							if (IPhysicalEntity* p = pItem->GetEntity()->GetPhysics())
								skip[n++] = p;
						const Vec3 look = pMe->GetViewRotation().GetColumn1();
						ray_hit hit;
						const bool any = FirstBlock(eye, look * (range + 2.0f), ent_all, skip, n, hit);
						IEntity* pHit = any && hit.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(hit.pCollider) : 0;
						IVehicle* pTheirs = pEnemy->GetLinkedVehicle();
						// (where the shot goes: the game casts its ray along the
						// movement state's fire direction, not along the view; the
						// sights bug was there, 27-52 degrees)
						float gunOff = -1.0f;
						IItem* pGunItem = pMe->GetCurrentItem();
						IWeapon* pGun = pGunItem ? pGunItem->GetIWeapon() : 0;
						IFireMode* pGunMode = pGun ? pGun->GetFireMode(pGun->GetCurrentFireMode()) : 0;
						if (IMovementController* pMC = pMe->GetMovementController())
						{
							SMovementState st;
							pMC->GetMovementState(st);
							const Vec3 toAim = (aim - st.weaponPosition).GetNormalizedSafe(look);
							gunOff = RAD2DEG(acos_tpl(clamp_tpl(st.fireDirection.GetNormalizedSafe(toAim).Dot(toAim), -1.0f, 1.0f)));
						}
						s_burstTrace.Format("[CoopAgent] burst at %s (%.0f m%s%s): the aim meets %s at %.1f m, %.2f m from the aim point; the gun %.1f deg off him, spread %.1f",
							pEnemy->GetEntity()->GetName(), range, pTheirs ? ", in " : "", pTheirs ? pTheirs->GetEntity()->GetName() : "",
							pHit ? pHit->GetName() : any ? "something static" : "nothing", any ? hit.dist : -1.0f, any ? hit.pt.GetDistance(aim) : -1.0f,
							gunOff, pGunMode ? pGunMode->GetSpread() : -1.0f);
					}
				}
				Fire(pMe, true);
			}
			else if (now >= s_bot.burstUntil)
			{
				Fire(pMe, false);
				s_bot.pauseUntil = now + (range > 30.0f ? 0.45f : 0.3f) + cry_frand() * 0.25f;
				s_bot.burstUntil = s_bot.pauseUntil + (range > 30.0f ? 0.15f : 0.22f) + cry_frand() * 0.15f;
			}
			else
				Fire(pMe, false);
		}
		else
			Fire(pMe, false);
		// the sights up far off while it stands or crouches still (the
		// spread a tenth), down to move or to change weapons
		// (wanted only up from cover, still: ZoomStep decides once it is
		// known whether it moves this frame; in the open it toggled with each
		// side step and never fired, the autotester's companion-fight-bridge)
		const Vec3 myPos = pMe->GetEntity()->GetWorldPos();
		s_bot.zoomWant = fightsWithIt && seen && aim.GetDistance(eye) > 10.0f && clip != 0
			&& ((s_bot.peekUp && s_bot.haveCover && Dist2D(s_bot.cover, myPos) < 1.5f) || smallFar);
		s_bot.doing.Format("fighting %s (%.0f m%s)", pEnemy->GetEntity()->GetName(), aim.GetDistance(eye), seen ? "" : ", out of sight");
	}

	// ------------------------------------------------------------------
	// hand grenades: at enemies standing together, or at the one it fought
	// hiding behind cover where it last saw him; never with one of its own
	// close to where it lands

	struct SGrenade
	{
		int phase;              // 0 none, 1 turning to the throw, 2 the pin out (key held), 3 thrown
		float phaseAt, nextAt, scanAt;
		EntityId target;
		Vec3 at;                // where it should land
		Vec3 targetAt;          // where the one it throws at was to be then
		float yaw, pitch, flight;
		string why;
		bool ordered;           // told to (the AI agent); orderTarget "" = the best one
		string orderTarget;
		float orderAt;
		EntityId hidden;        // the enemy it fought: where and when it last saw him
		Vec3 hiddenPos;
		float hiddenSeenAt;
		int switches;
		int thrown;
		float steadySince;      // aimed at the throw since (the host's game must have that aim too)
		int kills;              // how many it is to kill
		int need;               // and needs to (else it does not throw)
		float checkAt;          // when it looks again whether they are still there
		bool rechecked;         // looked again before letting go
		SGrenade(): phase(0), phaseAt(0), nextAt(0), scanAt(0), target(0), at(ZERO), targetAt(ZERO), yaw(0), pitch(0), flight(0), ordered(false), orderAt(0),
			hidden(0), hiddenPos(ZERO), hiddenSeenAt(-100), switches(0), thrown(0), steadySince(-1), kills(0), rechecked(false), need(2), checkAt(0) {}
	} s_gren;

	const float GRENADE_COOLDOWN = 14.0f;
	const float GRENADE_SAFE = 12.0f;       // nobody of its own this close to where it lands
	const float GRENADE_NEAR = 16.0f;       // it goes off up to 15 m around: never closer to itself

	IEntityClass* GrenadeClass()
	{
		static IEntityClass* s_pClass = 0;
		if (!s_pClass)
			s_pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass("explosivegrenade");
		return s_pClass;
	}

	int Grenades(CPlayer* pMe)
	{
		IInventory* pInventory = pMe->GetInventory();
		return pInventory && GrenadeClass() ? pInventory->GetAmmoCount(GrenadeClass()) : 0;
	}

	// the throw from the eye to there (22 m/s, 1.5 times that in strength
	// mode): the low arc, or the high one when the low one is blocked; it
	// must land before its 2.5 s fuse and nothing solid may be on the way
	// (leaves and grass let it through); false: out of reach or blocked
	bool GrenadeArc(CPlayer* pMe, const Vec3& eye, const Vec3& to, float& pitch, float& flight)
	{
		float v = 22.0f;
		if (CNanoSuit* pSuit = pMe->GetNanoSuit())
			if (pSuit->GetMode() == NANOMODE_STRENGTH)
				v *= 1.5f;
		const float g = 9.8f;
		const float d = Dist2D(eye, to);
		const float h = to.z - eye.z;
		const float disc = v * v * v * v - g * (g * d * d + 2.0f * h * v * v);
		if (disc < 0.0f || d < 1.0f)
			return false;
		const Vec3 flat = Vec3(to.x - eye.x, to.y - eye.y, 0).GetNormalizedSafe(Vec3(0, 1, 0));
		IPhysicalEntity* pSkip = pMe->GetEntity()->GetPhysics();
		for (int k = 0; k < 2; ++k)
		{
			const float a = atan_tpl((v * v + (k ? 1.0f : -1.0f) * sqrt_tpl(disc)) / (g * d));
			const float t = d / (v * cos_tpl(a));
			if (t > 2.1f)
				continue;
			// it leaves the hand, lower and to the right of the eyes: nothing
			// close in front there either (a pallet, a rock, the cover it
			// stands behind would throw it back at its feet)
			const Vec3 dir0 = flat * cos_tpl(a) + Vec3(0, 0, sin_tpl(a));
			const Vec3 right(flat.y, -flat.x, 0);
			bool clear = true;
			static const float s_hand[4][2] = { { 0.35f, -0.35f }, { 0.35f, 0.0f }, { -0.25f, -0.2f }, { 0.0f, -0.5f } };
			for (int h = 0; h < 4 && clear; ++h)
			{
				ray_hit hit;
				const Vec3 from = eye + right * s_hand[h][0] + Vec3(0, 0, s_hand[h][1]) - flat * 0.2f;
				if (FirstBlock(from, dir0 * 3.0f, ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid, &pSkip, pSkip ? 1 : 0, hit, eT_Walk))
					clear = false;
			}
			// the arc in 16 pieces, three rays side by side (it is no point: a
			// post or a branch just beside the middle throws it back)
			Vec3 prev = eye;
			for (int i = 1; i <= 16 && clear; ++i)
			{
				const float ti = t * i / 16.0f;
				const Vec3 p = eye + flat * (v * cos_tpl(a) * ti) + Vec3(0, 0, v * sin_tpl(a) * ti - 0.5f * g * ti * ti);
				for (int s = -1; s <= 1 && clear; ++s)
				{
					const Vec3 side = right * (0.2f * s);
					ray_hit hit;
					if (FirstBlock(prev + side, p - prev, ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid, &pSkip, pSkip ? 1 : 0, hit, eT_Walk)
						&& hit.pt.GetDistance(to) > 2.5f)
						clear = false;
				}
				prev = p;
			}
			if (clear)
			{
				pitch = a;
				flight = t;
				return true;
			}
		}
		return false;
	}

	// nobody of its own (players, friendly soldiers) close to there
	bool GrenadeSafe(const Vec3& at)
	{
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (pActor->GetHealth() <= 0 || pActor->GetEntity()->IsHidden() || Hostile(pActor))
				continue;
			if (pActor->GetEntity()->GetWorldPos().GetDistance(at) < GRENADE_SAFE)
				return false;
		}
		return true;
	}

	// where the enemies go: their speed from where they were half a second
	// ago (a running one is not where it lands)
	struct STrack { Vec3 pos; float at; Vec3 vel; int still; };   // still: half seconds standing in a row
	std::map<EntityId, STrack> s_tracks;

	Vec3 Predict(IActor* pActor, float ahead)
	{
		const Vec3 p = pActor->GetEntity()->GetWorldPos();
		std::map<EntityId, STrack>::iterator it = s_tracks.find(pActor->GetEntityId());
		return it == s_tracks.end() ? p : p + it->second.vel * ahead;
	}

	void TrackEnemies()
	{
		const float now = Now();
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (!Hostile(pActor))
				continue;
			const Vec3 p = pActor->GetEntity()->GetWorldPos();
			STrack& t = s_tracks[pActor->GetEntityId()];
			if (t.at <= 0.0f || now - t.at > 2.0f)
			{
				t.pos = p;
				t.at = now;
				t.vel.zero();
				t.still = 0;
			}
			else if (now - t.at >= 0.5f)
			{
				t.vel = (p - t.pos) / (now - t.at);
				t.still = t.vel.GetLength() < 1.0f ? t.still + 1 : 0;
				t.vel.z = 0.0f;
				t.pos = p;
				t.at = now;
			}
		}
	}

	// a grenade's damage to an enemy so far from where it goes off, as the
	// game works it out (all of it within 5 m, then less and less to 15 m),
	// less behind something solid
	float GrenadeDamage(const Vec3& at, const Vec3& foe, float extra)
	{
		const float d = foe.GetDistance(at) + extra;
		float effect = 1.0f;
		if (d > 5.0f)
		{
			const float k = max(0.0f, (10.0f - min(d - 5.0f, 10.0f)) / 10.0f);
			effect = k * k;
		}
		IPhysicalEntity* pSkip = 0;
		ray_hit hit;
		if (FirstBlock(at + Vec3(0, 0, 0.5f), foe + Vec3(0, 0, 1.0f) - (at + Vec3(0, 0, 0.5f)), ent_static | ent_rigid | ent_sleeping_rigid, &pSkip, 0, hit, eT_Walk))
			effect *= 0.4f;
		return 250.0f * effect;
	}

	// the enemies it knows of now, where they will be when it goes off, their health
	struct SFoe { IActor* pActor; Vec3 at; bool known; bool still; float health; };

	void GrenadeFoes(CPlayer* pMe, const Vec3& pos, const Vec3& eye, float ahead, std::vector<SFoe>& foes)
	{
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (!Hostile(pActor) || pActor->GetLinkedVehicle())
				continue;
			IEntity* pEntity = pActor->GetEntity();
			if (pEntity->GetWorldPos().GetDistance(pos) > 50.0f)
				continue;
			const bool seen = Visible(pMe, eye, pEntity, AimPoint(pEntity));
			const bool hiding = !seen && pActor->GetEntityId() == s_gren.hidden && Now() - s_gren.hiddenSeenAt < 8.0f
				&& pEntity->GetWorldPos().GetDistance(s_gren.hiddenPos) < 4.0f;
			std::map<EntityId, STrack>::const_iterator tr = s_tracks.find(pActor->GetEntityId());
			const bool still = tr != s_tracks.end() && tr->second.still >= 2;
			// a soldier has 180 on the host (this game may scale it)
			const float health = 180.0f * min(1.0f, (float)pActor->GetHealth() / (float)max(1, pActor->GetMaxHealth()));
			SFoe f = { pActor, Predict(pActor, ahead), seen || hiding, still, health };
			foes.push_back(f);
		}
	}

	// how many it would kill (and hurt) going off there: with room for where
	// it lands and where they step meanwhile (2.5 m; 4 m for a running one)
	int GrenadeKills(const std::vector<SFoe>& foes, const Vec3& at, int* pHurt = 0)
	{
		int kills = 0, hurt = 0;
		for (size_t k = 0; k < foes.size(); ++k)
		{
			const float dmg = GrenadeDamage(at, foes[k].at, foes[k].still ? 2.5f : 4.0f);
			if (dmg >= foes[k].health)
				++kills;
			else if (dmg > 30.0f)
				++hurt;
		}
		if (pHurt)
			*pHurt = hurt;
		return kills;
	}

	// where to throw: grenades are few to waste one on, so only where it
	// would kill three (two when it has four or more), counted with the
	// game's damage, their health (a hurt one dies farther away) and room for
	// where it lands, at where they will be when it goes off. The places
	// tried: at each enemy it knows of, between each two, the middle of
	// each group. 16 to 32 m away, a clear throw, none of its own close.
	// Told to (the AI agent): one will do
	bool PickGrenadeTarget(CPlayer* pMe, const Vec3& pos, const Vec3& eye, const string& name, bool ordered, int left)
	{
		// measured: where it counted on two it killed 1.1 a throw (they step
		// away, the soldiers dodge a grenade they see), where it counted on
		// three it killed three: three, or two when it has grenades to spare
		const int need = ordered ? 1 : (left >= 4 ? 2 : 3);
		// the throw starts in about 1.5 s and flies about 1.2 s
		std::vector<SFoe> foes;
		GrenadeFoes(pMe, pos, eye, 2.7f, foes);
		std::vector<std::pair<Vec3, size_t> > places;
		for (size_t i = 0; i < foes.size(); ++i)
		{
			if (!foes[i].known)
				continue;
			if (!name.empty() && stricmp(name.c_str(), foes[i].pActor->GetEntity()->GetName()))
				continue;
			places.push_back(std::make_pair(foes[i].at, i));
			Vec3 sum(foes[i].at);
			int n = 1;
			for (size_t k = 0; k < foes.size(); ++k)
				if (k != i && foes[k].at.GetDistance(foes[i].at) < 9.0f)
				{
					places.push_back(std::make_pair((foes[i].at + foes[k].at) * 0.5f, i));
					if (foes[k].at.GetDistance(foes[i].at) < 6.0f)
					{
						sum += foes[k].at;
						++n;
					}
				}
			if (n > 2)
				places.push_back(std::make_pair(sum / (float)n, i));
		}
		float bestScore = 0.0f;
		for (size_t p = 0; p < places.size(); ++p)
		{
			Vec3 aim = places[p].first;
			const size_t i = places[p].second;
			aim.z = foes[i].at.z;
			int hurt = 0;
			const int kills = GrenadeKills(foes, aim, &hurt);
			if (kills < need)
				continue;
			const float d = Dist2D(aim, pos);
			if (d < GRENADE_NEAR || d > 32.0f || fabsf(aim.z - pos.z) > 6.0f)
				continue;
			// more of them killed first, then more of them hurt, then nearer
			const float score = kills * 10.0f + hurt * 2.0f + (32.0f - d) * 0.05f;
			if (score <= bestScore || !GrenadeSafe(aim))
				continue;
			// it skids on 1.4 m on landing (23 throws measured): it lands short
			const Vec3 throwAt = aim - Vec3(aim.x - pos.x, aim.y - pos.y, 0).GetNormalizedSafe(Vec3(0, 1, 0)) * 1.4f;
			float pitch, flight;
			if (!GrenadeArc(pMe, eye, throwAt + Vec3(0, 0, 0.3f), pitch, flight))
				continue;
			bestScore = score;
			s_gren.target = foes[i].pActor->GetEntityId();
			s_gren.at = aim;
			s_gren.targetAt = foes[i].at;
			s_gren.yaw = Yaw(throwAt - eye);
			s_gren.need = need;
			s_gren.pitch = pitch;
			s_gren.flight = flight;
			s_gren.kills = kills;
			s_gren.why.Format("%d to be killed, %d hurt", kills, hurt);
		}
		return bestScore > 0.0f;
	}

	// one step of it; true while it throws (no firing, no walking meanwhile)
	bool GrenadeStep(CPlayer* pMe, const Vec3& pos, const Vec3& eye, IActor* pEnemy)
	{
		TrackEnemies();
		if (pEnemy && Visible(pMe, eye, pEnemy->GetEntity(), AimPoint(pEnemy->GetEntity())))
		{
			s_gren.hidden = pEnemy->GetEntityId();
			s_gren.hiddenPos = pEnemy->GetEntity()->GetWorldPos();
			s_gren.hiddenSeenAt = Now();
		}
		COffHand* pOffHand = static_cast<COffHand*>(pMe->GetWeaponByClass(CItem::sOffHandClass));
		if (!pOffHand)
			return false;
		const float now = Now();
		if (s_gren.phase == 0)
		{
			if (s_gren.ordered && now - s_gren.orderAt > 8.0f)
			{
				Event("no grenade: %s", Grenades(pMe) <= 0 ? "none left" : "no enemy in reach (16-32 m) with a clear throw and none of its own close");
				s_gren.ordered = false;
			}
			if (!s_gren.ordered && (now < s_gren.nextAt || !s_bot.fireAtWill))
				return false;
			if (now < s_gren.scanAt || now < s_bot.reloadAt || now < s_bot.switchAt || Grenades(pMe) <= 0)
				return false;
			s_gren.scanAt = now + 0.5f;
			if (pOffHand->GetOffHandState() != eOHS_INIT_STATE)
				return false;
			// the explosive ones in the left hand (not the flashbangs, the smoke)
			IFireMode* pMode = pOffHand->GetFireMode(pOffHand->GetCurrentFireMode());
			if (!pMode || pMode->GetAmmoType() != GrenadeClass())
			{
				if (s_gren.switches < 4)
				{
					++s_gren.switches;
					Press(pMe, g_pGame->Actions().handgrenade, true);
					Press(pMe, g_pGame->Actions().handgrenade, false);
				}
				return false;
			}
			s_gren.switches = 0;
			if (!PickGrenadeTarget(pMe, pos, eye, s_gren.ordered ? s_gren.orderTarget : string(), s_gren.ordered, Grenades(pMe)))
				return false;
			s_gren.ordered = false;
			s_gren.phase = 1;
			s_gren.phaseAt = now;
			s_gren.steadySince = -1.0f;
			s_gren.rechecked = false;
			Fire(pMe, false);
			Event("throws a grenade at %s (%s, %.0f m, %.0f degrees up, %.1f s in the air, at %s from %s)", NameOf(s_gren.target), s_gren.why.c_str(),
				Dist2D(s_gren.at, pos), RAD2DEG(s_gren.pitch), s_gren.flight, Vec(s_gren.at).c_str(), Vec(pos).c_str());
		}
		// before the pin is out: still there? (the throw takes 2 or 3 s; a
		// group that broke up is not worth a grenade any more)
		if (s_gren.phase == 1 && now >= s_gren.checkAt)
		{
			s_gren.checkAt = now + 0.25f;
			std::vector<SFoe> foes;
			GrenadeFoes(pMe, pos, eye, 2.5f, foes);
			const int kills = GrenadeKills(foes, s_gren.at);
			// chosen for three: still worth it with two left there
			if (kills < max(1, min(s_gren.need, 2)))
			{
				Event("no grenade after all: they moved (%d to be killed there now)", kills);
				s_gren.phase = 0;
				s_gren.nextAt = now + 2.0f;
				return false;
			}
		}
		Fire(pMe, false);
		s_ctl.look = true;
		s_ctl.yaw = s_gren.yaw;
		s_ctl.pitch = s_gren.pitch;
		s_ctl.turnRate = 6.0f;
		s_ctl.moveDir.zero();
		float yaw, pitch;
		ViewAngles(pMe, yaw, pitch);
		const float off = fabsf(Wrap(s_gren.yaw - yaw)) + fabsf(s_gren.pitch - pitch);
		s_bot.doing.Format("throwing a grenade at %s", NameOf(s_gren.target));
		if (s_gren.phase == 1)
		{
			// a teammate walked there meanwhile, or it cannot turn there: no throw
			if (!GrenadeSafe(s_gren.at) || now - s_gren.phaseAt > 3.0f)
			{
				Event("no grenade after all: %s", now - s_gren.phaseAt > 3.0f ? "could not turn to the throw" : "one of its own came close to it");
				s_gren.phase = 0;
				s_gren.nextAt = now + 4.0f;
				return false;
			}
			// aimed and held there a moment: the host's game, which throws it,
			// has its aim a little later
			if (off >= 0.04f)
				s_gren.steadySince = -1.0f;
			else if (s_gren.steadySince < 0.0f)
				s_gren.steadySince = now;
			else if (now - s_gren.steadySince > 0.3f)
			{
				Press(pMe, g_pGame->Actions().grenade, true);
				s_gren.phase = 2;
				s_gren.phaseAt = now;
			}
			return true;
		}
		if (s_gren.phase == 2)
		{
			// the pin out (the hand ready), then let go
			const bool ready = pOffHand->GetOffHandState() == eOHS_HOLDING_GRENADE;
			// about to let go: still as good there (they moved meanwhile)? Else
			// the best place now (the pin is out: it goes somewhere)
			if (ready && !s_gren.rechecked && now - s_gren.phaseAt > 0.4f)
			{
				s_gren.rechecked = true;
				std::vector<SFoe> foes;
				GrenadeFoes(pMe, pos, eye, s_gren.flight + 0.3f, foes);
				const int now_kills = GrenadeKills(foes, s_gren.at);
				if (now_kills < s_gren.kills)
				{
					const Vec3 was = s_gren.at;
					if (PickGrenadeTarget(pMe, pos, eye, string(), true, 99) && Dist2D(s_gren.at, was) > 1.0f)
						Event("throws elsewhere: %s (there now only %d)", s_gren.why.c_str(), now_kills);
				}
			}
			if (off >= 0.04f)
				s_gren.steadySince = now;
			if ((ready && now - s_gren.steadySince > 0.4f && now - s_gren.phaseAt > 0.5f) || now - s_gren.phaseAt > 3.0f)
			{
				Press(pMe, g_pGame->Actions().grenade, false);
				CryLogAlways("[CoopAgent] grenade let go: aimed at %s from %s", Vec(s_gren.at).c_str(), Vec(pos).c_str());
				s_gren.phase = 3;
				s_gren.phaseAt = now;
				++s_gren.thrown;
			}
			return true;
		}
		// thrown: the direction kept a moment (it leaves the hand a little later)
		if (now - s_gren.phaseAt < 0.6f && pOffHand->GetOffHandState() != eOHS_INIT_STATE)
			return true;
		if (now - s_gren.phaseAt < 0.6f)
			return true;
		s_gren.phase = 0;
		s_gren.nextAt = now + GRENADE_COOLDOWN + cry_frand() * 6.0f;
		return false;
	}

	// ------------------------------------------------------------------
	// the LAW and C4 against vehicles: the enemy's (a crew of theirs in it)
	// and those an objective wants destroyed (Harbor's AA guns). It carried
	// both from the host's loadout and never used them: it lay pinned by a
	// boat's gunner, "no line of fire at AAA1_pilot" by the AA gun the host
	// then blew up with C4 (the user's games of 2026-10-25). Never with one
	// of its own close to where it goes off: it waits and asks him to step
	// away

	const float LAW_NEAR = 15.0f;       // the rocket goes off at least that far from it (its blast 8 m, a vehicle's 10 m)
	const float C4_AWAY = 17.0f;        // set off from at least that far from its charges (theirs 12 m, the vehicle's blast 10 m)
	const float C4_LEAST = 14.0f;       // never closer than that to one of them
	const float LAW_FRIEND = 12.0f;     // nobody of its own that close to where a rocket goes off
	const float C4_FRIEND = 15.0f;      // nor to a charge
	const float FALL_FRIEND = 22.0f;    // nor under a flying one, that far round (it comes down where it falls)
	const float HEAVY_LEASH = 100.0f;   // vehicles within that of the one it follows; a job ends 110 m from him

	IEntityClass* ClassNamed(const char* name)
	{
		return gEnv->pEntitySystem->GetClassRegistry()->FindClass(name);
	}

	IItem* ItemOf(CPlayer* pMe, const char* cls)
	{
		IInventory* pInventory = pMe->GetInventory();
		IEntityClass* pClass = ClassNamed(cls);
		const EntityId id = pInventory && pClass ? pInventory->GetItemByClass(pClass) : 0;
		return id ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(id) : 0;
	}

	IFireMode* FireModeOf(IItem* pItem)
	{
		IWeapon* pWeapon = pItem ? pItem->GetIWeapon() : 0;
		return pWeapon ? pWeapon->GetFireMode(pWeapon->GetCurrentFireMode()) : 0;
	}

	// the rockets in its LAW (one LAW at a time: an empty one drops by itself)
	int Rockets(CPlayer* pMe)
	{
		IFireMode* pMode = FireModeOf(ItemOf(pMe, "LAW"));
		return pMode ? pMode->GetAmmoCount() : 0;
	}

	// its C4 charges
	int Charges(CPlayer* pMe)
	{
		IInventory* pInventory = pMe->GetInventory();
		IEntityClass* pAmmo = ClassNamed("c4explosive");
		return pInventory && pAmmo && ItemOf(pMe, "C4") ? pInventory->GetAmmoCount(pAmmo) : 0;
	}

	// rockets that destroy one (hits on the hull, from the vehicles' damage
	// multipliers and the user's games: one for a jeep, a truck, a boat, an
	// AA gun, two for the helicopter), and whether a charge is planted on it
	// by hand (not on boats, not on what flies)
	struct SHeavyKind { const char* cls; int rockets; bool c4; };
	const SHeavyKind* HeavyKind(IVehicle* pVehicle)
	{
		static const SHeavyKind s_kinds[] = {
			{ "Asian_ltv", 1, true }, { "Asian_truck", 1, true }, { "US_smallboat", 1, false }, { "Civ_speedboat", 1, false },
			{ "Asian_aaa", 1, true }, { "Asian_helicopter", 2, false }, { "US_apc", 2, true }, { "Asian_apc", 2, true },
			{ "Asian_tank", 3, true }, { "Asian_patrolboat", 3, false },
		};
		static const SHeavyKind s_other = { "", 2, true };
		const char* cls = pVehicle->GetEntity()->GetClass()->GetName();
		for (size_t i = 0; i < sizeof(s_kinds) / sizeof(s_kinds[0]); ++i)
			if (!stricmp(cls, s_kinds[i].cls))
				return &s_kinds[i];
		return &s_other;
	}

	// its own rockets that went off at a vehicle, and its blasts lately
	// (OnExplosion): a client never learns a vehicle's damage ("the rocket
	// did not damage AAA_2 (0%)" while the host's game had it destroyed)
	std::map<EntityId, int> s_rocketsIn;
	struct SOwnBlast { Vec3 pos; float at; };
	std::deque<SOwnBlast> s_ownBlasts;

	// the rockets still to go into it
	int RocketsFor(IVehicle* pVehicle)
	{
		std::map<EntityId, int>::const_iterator it = s_rocketsIn.find(pVehicle->GetEntityId());
		return max(1, HeavyKind(pVehicle)->rockets - (it == s_rocketsIn.end() ? 0 : it->second));
	}

	// one of its blasts at the vehicle since then
	bool OwnBlastAt(IVehicle* pVehicle, float since)
	{
		AABB box;
		pVehicle->GetEntity()->GetWorldBounds(box);
		if (box.IsEmpty())
			return false;
		box.Expand(Vec3(3.0f, 3.0f, 3.0f));
		for (size_t i = 0; i < s_ownBlasts.size(); ++i)
			if (s_ownBlasts[i].at >= since && box.IsContainPoint(s_ownBlasts[i].pos))
				return true;
		return false;
	}

	// a crew of the enemy's in it (inside a tank or an APC they are hidden:
	// not Hostile()'s test)
	bool CrewHostile(IVehicle* pVehicle)
	{
		for (TVehicleSeatId s = 1; s <= (TVehicleSeatId)pVehicle->GetSeatCount(); ++s)
		{
			IVehicleSeat* pSeat = pVehicle->GetSeatById(s);
			IActor* pActor = pSeat ? ActorOf(pSeat->GetPassenger()) : 0;
			bool hostile = false;
			int alert = 0;
			if (pActor && !pActor->IsPlayer() && pActor->GetHealth() > 0 && CoopAI::GetMirroredAI(pActor->GetEntityId(), hostile, alert) && hostile)
				return true;
		}
		return false;
	}

	bool HasPlayer(IVehicle* pVehicle)
	{
		for (TVehicleSeatId s = 1; s <= (TVehicleSeatId)pVehicle->GetSeatCount(); ++s)
		{
			IVehicleSeat* pSeat = pVehicle->GetSeatById(s);
			IActor* pActor = pSeat ? ActorOf(pSeat->GetPassenger()) : 0;
			if (pActor && pActor->IsPlayer())
				return true;
		}
		return false;
	}

	// the enemy's: a crew of theirs in it, or of their army's (Asian_) with
	// none of ours in it (never one of ours: an objective's marker on the LTV
	// or the VTOL the players are to get into)
	bool EnemyVehicle(IVehicle* pVehicle)
	{
		return !HasPlayer(pVehicle) && (CrewHostile(pVehicle) || !strnicmp(pVehicle->GetEntity()->GetClass()->GetName(), "Asian_", 6));
	}

	// not driving (a charge is planted by hand)
	bool StandsStill(IVehicle* pVehicle)
	{
		pe_status_dynamics dyn;
		IPhysicalEntity* pPhys = pVehicle->GetEntity()->GetPhysics();
		return !pPhys || !pPhys->GetStatus(&dyn) || dyn.v.GetLength() < 1.0f;
	}

	// it flies: comes down somewhere else when hit
	bool Flies(IVehicle* pVehicle)
	{
		IVehicleMovement* pMovement = pVehicle->GetMovement();
		return pMovement && pMovement->GetMovementType() == IVehicleMovement::eVMT_Air;
	}

	// an objective's words (its id without the level's name - Rescue, Tank -,
	// its label, its text), lower case
	string LabelWords(const char* label)
	{
		string s = label ? label : "";
		s.MakeLower();
		if (!s.empty() && s[0] == '@')
		{
			// "@harbor_aaa1_loc", "@tank_task_push_train": past the level's name
			// and "task_"
			const size_t under = s.find('_');
			s = under == string::npos ? string() : s.substr(under + 1);
			if (!strncmp(s.c_str(), "task_", 5))
				s = s.substr(5);
		}
		return s;
	}

	string ObjectiveWords(const CHUDMissionObjective& o)
	{
		const char* id = o.GetID();
		const char* dot = strchr(id, '.');
		string text = string(dot ? dot + 1 : id);
		text.MakeLower();
		return text + " " + LabelWords(o.GetShortDescription()) + " " + LabelWords(o.GetMapLabel());
	}

	bool HasWord(const string& text, const char* const* words, size_t n)
	{
		for (size_t i = 0; i < n; ++i)
			if (strstr(text.c_str(), words[i]))
				return true;
		return false;
	}

	// an objective that sends the players into a vehicle, after it, to a
	// place, or to keep it whole (its marker on that vehicle is no target)
	bool KeepsVehicle(const CHUDMissionObjective& o)
	{
		static const char* const s_words[] = { "get_in", "getin", "enter", "drive", "board", "retrieve", "escort", "protect", "follow", "reach",
			"meet", "steal", "defend", "rescue", "evacuat", "extract", "rendezvous", "get_to", "land_at", "investigate", "secure", "infiltrate",
			"proceed", "go_to", "find", "push", "paint", "storage" };
		return HasWord(ObjectiveWords(o), s_words, sizeof(s_words) / sizeof(s_words[0]));
	}

	// an objective about destroying something (Harbor's "@Harbor_AAA1_Loc"
	// markers by the AA guns): only then a vehicle by its marker is its
	// target, unless the enemy sits in it
	bool DestroyObjective(const CHUDMissionObjective& o)
	{
		static const char* const s_words[] = { "destroy", "aaa", "tank", "heli", "boat", "truck", "apc", "jammer", "blow" };
		return HasWord(ObjectiveWords(o), s_words, sizeof(s_words) / sizeof(s_words[0]));
	}

	// what the active objectives want destroyed or killed, from its own HUD
	// (the host sends it every objective, its state and its marker): the
	// marked enemy's vehicle or soldier, or the enemy's vehicle by the marker
	// (Harbor's AA guns stand 2-3 m from theirs) - the one first found, kept
	// for that objective (once destroyed, no other one by it). Every 2 s
	std::map<string, EntityId> s_objVehicle;
	void ScanObjectives()
	{
		static float s_scanAt = 0.0f;
		if (Now() < s_scanAt)
			return;
		s_scanAt = Now() + 2.0f;
		std::vector<SObjTarget> found;
		std::map<string, EntityId> kept;
		CHUD* pHUD = g_pGame->GetHUD();
		IVehicleSystem* pVehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
		{
			IVehicleIteratorPtr it = pVehicles->CreateVehicleIterator();
			while (IVehicle* pV = it->Next())
				if (HasPlayer(pV))
					s_playerVehicles.insert(pV->GetEntityId());
		}
		const std::vector<CHUDMissionObjective>* pObjectives = pHUD ? &pHUD->GetMissionObjectiveSystem().GetObjectives() : 0;
		for (size_t i = 0; pObjectives && i < pObjectives->size(); ++i)
		{
			const CHUDMissionObjective& o = (*pObjectives)[i];
			IEntity* pMarker = o.IsActivated() && o.GetTrackedEntity() ? gEnv->pEntitySystem->GetEntity(o.GetTrackedEntity()) : 0;
			if (!pMarker)
				continue;
			SObjTarget t;
			t.id = 0;
			t.objective = o.GetID();
			t.vehicle = false;
			std::map<string, EntityId>::const_iterator was = s_objVehicle.find(t.objective);
			if (IActor* pA = ActorOf(pMarker->GetId()))
			{
				bool hostile = false;
				int alert = 0;
				if (!pA->IsPlayer() && pA->GetHealth() > 0 && CoopAI::GetMirroredAI(pA->GetEntityId(), hostile, alert) && hostile)
					t.id = pA->GetEntityId();
			}
			else if (KeepsVehicle(o))
				continue;
			else if (was != s_objVehicle.end())
			{
				// (the one it had for it: while it stands, not another; one by
				// the marker only while it stays by it and no player took it)
				IVehicle* pV = pVehicles->GetVehicle(was->second);
				const bool marked = was->second == pMarker->GetId();
				if (pV && !Wrecked(pV) && !pV->GetEntity()->IsHidden() && EnemyVehicle(pV) && (!s_playerVehicles.count(was->second) || marked || DestroyObjective(o))
					&& (marked || pV->GetEntity()->GetWorldPos().GetDistance(pMarker->GetWorldPos()) < 12.0f))
				{
					t.id = was->second;
					t.vehicle = true;
				}
				else if (!pV || Wrecked(pV))
					kept[t.objective] = was->second;
			}
			else if (IVehicle* pV = pVehicles->GetVehicle(pMarker->GetId()))
			{
				if (!Wrecked(pV) && EnemyVehicle(pV))
				{
					t.id = pMarker->GetId();
					t.vehicle = true;
				}
			}
			else
			{
				const Vec3 at = pMarker->GetWorldPos();
				const bool destroy = DestroyObjective(o);
				float best = 8.0f;
				IVehicleIteratorPtr it = pVehicles->CreateVehicleIterator();
				while (IVehicle* pV = it->Next())
				{
					if (Wrecked(pV) || pV->GetEntity()->IsHidden() || !EnemyVehicle(pV) || s_playerVehicles.count(pV->GetEntityId()))
						continue;
					// (by a marker of an objective that is not about destroying
					// something - a meeting point, a command post - only one with
					// the enemy in it)
					if (!destroy && !CrewHostile(pV))
						continue;
					const float d = pV->GetEntity()->GetWorldPos().GetDistance(at);
					if (d < best)
					{
						best = d;
						t.id = pV->GetEntityId();
						t.vehicle = true;
					}
				}
			}
			if (t.vehicle && t.id)
				kept[t.objective] = t.id;
			// (two objectives on one target: once)
			bool twice = false;
			for (size_t k = 0; k < found.size() && !twice; ++k)
				twice = found[k].id == t.id;
			if (t.id && !twice)
				found.push_back(t);
		}
		s_objVehicle.swap(kept);
		// (each change in the log)
		for (size_t i = 0; i < found.size(); ++i)
		{
			bool known = false;
			for (size_t k = 0; k < s_objTargets.size() && !known; ++k)
				known = s_objTargets[k].id == found[i].id;
			if (!known)
				CryLogAlways("[CoopAgent] objective %s: %s %s is to be %s", found[i].objective.c_str(), found[i].vehicle ? "the vehicle" : "the enemy",
					NameOf(found[i].id), found[i].vehicle ? "destroyed" : "killed");
		}
		for (size_t k = 0; k < s_objTargets.size(); ++k)
		{
			bool still = false;
			for (size_t i = 0; i < found.size() && !still; ++i)
				still = s_objTargets[k].id == found[i].id;
			if (!still)
				CryLogAlways("[CoopAgent] objective %s: %s is no target any more", s_objTargets[k].objective.c_str(), NameOf(s_objTargets[k].id));
		}
		s_objTargets.swap(found);
	}

	// where a rocket goes into it: the middle of its box, lower down (a
	// helicopter's box holds its rotor, a truck's middle may be air)
	void VehicleAims(IVehicle* pVehicle, Vec3 aims[2])
	{
		AABB box;
		pVehicle->GetEntity()->GetWorldBounds(box);
		if (box.IsEmpty())
		{
			aims[0] = aims[1] = pVehicle->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.0f);
			return;
		}
		const Vec3 c = box.GetCenter();
		const float h = box.max.z - box.min.z;
		aims[0] = Vec3(c.x, c.y, box.min.z + h * 0.45f);
		aims[1] = Vec3(c.x, c.y, box.min.z + h * 0.25f);
	}

	// a rocket from there toward that point of the vehicle meets the vehicle
	// (or one of its crew) first; where. It flies through leaves and grass
	// (pierceability 8: its own guiding ray's), not through the ground
	bool RocketReaches(CPlayer* pMe, const Vec3& from, IVehicle* pVehicle, const Vec3& aim, Vec3& impact)
	{
		IPhysicalEntity* skip[2];
		int n = 0;
		if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (s_heldPhys)
			skip[n++] = s_heldPhys;
		ray_hit hits[4];
		for (int i = 0; i < 4; ++i)
		{
			hits[i].dist = -1.0f;
			hits[i].pCollider = 0;
		}
		const int flags = (geom_colltype_ray << rwi_colltype_bit) | rwi_colltype_any | (8 & rwi_pierceability_mask) | (geom_colltype14 << rwi_colltype_bit);
		gEnv->pPhysicalWorld->RayWorldIntersection(from, (aim - from) * 1.1f, ent_all, flags, hits, 4, skip, n);
		if (hits[0].dist < 0.0f || !hits[0].pCollider)
			return false;
		impact = hits[0].pt;
		IEntity* pHit = gEnv->pEntitySystem->GetEntityFromPhysics(hits[0].pCollider);
		if (pHit == pVehicle->GetEntity())
			return true;
		IActor* pActor = pHit ? ActorOf(pHit->GetId()) : 0;
		return pActor && pActor->GetLinkedVehicle() == pVehicle;
	}

	// a shot at it from there: the point to aim at (and which), where it
	// hits; a flying one not right over it (it comes down there)
	bool LawShot(CPlayer* pMe, const Vec3& from, const Vec3& pos, IVehicle* pVehicle, int& index, Vec3& aim, Vec3& impact)
	{
		if (Flies(pVehicle) && Dist2D(pVehicle->GetEntity()->GetWorldPos(), pos) < FALL_FRIEND)
			return false;
		Vec3 aims[2];
		VehicleAims(pVehicle, aims);
		for (int k = 0; k < 2; ++k)
			if (RocketReaches(pMe, from, pVehicle, aims[k], impact) && impact.GetDistance(pos) >= LAW_NEAR)
			{
				index = k;
				aim = aims[k];
				return true;
			}
		return false;
	}

	// the side of the vehicle toward it, about a metre up: where a ray from
	// its chest meets the hull
	bool HullPoint(CPlayer* pMe, const Vec3& pos, IVehicle* pVehicle, Vec3& hull)
	{
		AABB box;
		pVehicle->GetEntity()->GetWorldBounds(box);
		if (box.IsEmpty())
			return false;
		const Vec3 from = pos + Vec3(0, 0, 1.0f);
		const Vec3 c = box.GetCenter();
		const Vec3 to(c.x, c.y, min(c.z, box.min.z + 1.1f));
		IPhysicalEntity* skip[2];
		int n = 0;
		if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (s_heldPhys)
			skip[n++] = s_heldPhys;
		ray_hit hit;
		hit.pCollider = 0;
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(from, to - from, ent_rigid | ent_sleeping_rigid | ent_static | ent_terrain, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, skip, n)
			|| !HitIs(hit, pVehicle->GetEntity()))
			return false;
		hull = hit.pt;
		return true;
	}

	// where its own charges are (a projectile is never in the proximity
	// grid: the weapon system's list of them, its own by their owner)
	void OwnCharges(CPlayer* pMe, std::vector<Vec3>& out)
	{
		out.clear();
		CWeaponSystem* pWeapons = g_pGame->GetWeaponSystem();
		if (!pWeapons)
			return;
		SProjectileQuery query;
		query.box = AABB(Vec3(ZERO), Vec3(ZERO));    // (empty - min == max - is all of them; its constructor leaves the box unset)
		query.ammoName = "c4explosive";
		pWeapons->QueryProjectiles(query);
		for (int i = 0; i < query.nCount; ++i)
		{
			IEntity* pEntity = query.pResults[i];
			if (!pEntity || stricmp(pEntity->GetClass()->GetName(), "c4explosive"))
				continue;
			CProjectile* pProjectile = pWeapons->GetProjectile(pEntity->GetId());
			if (pProjectile && pProjectile->GetOwnerId() == pMe->GetEntityId())
				out.push_back(pEntity->GetWorldPos());
		}
	}

	// its charges on the vehicle (in its box, a little grown)
	int ChargesOn(CPlayer* pMe, IVehicle* pVehicle)
	{
		AABB box;
		pVehicle->GetEntity()->GetWorldBounds(box);
		if (box.IsEmpty())
			return 0;
		box.Expand(Vec3(0.8f, 0.8f, 0.8f));
		std::vector<Vec3> charges;
		OwnCharges(pMe, charges);
		int n = 0;
		for (size_t i = 0; i < charges.size(); ++i)
			n += box.IsContainPoint(charges[i]) ? 1 : 0;
		return n;
	}

	// a vehicle of the players' (one sits in it, or sat in it) with a charge
	// of its on it (the detonator sets off all of them); 0: none
	IVehicle* ChargeOnOurs(const std::vector<Vec3>& charges, IVehicle* pExcept)
	{
		if (charges.empty())
			return 0;
		IVehicleIteratorPtr it = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pV = it->Next())
		{
			if (pV == pExcept || Wrecked(pV) || !(HasPlayer(pV) || (s_playerVehicles.count(pV->GetEntityId()) && !ObjectiveTarget(pV->GetEntityId()))))
				continue;
			AABB box;
			pV->GetEntity()->GetWorldBounds(box);
			if (box.IsEmpty())
				continue;
			box.Expand(Vec3(0.5f, 0.5f, 0.5f));
			for (size_t i = 0; i < charges.size(); ++i)
				if (box.IsContainPoint(charges[i]))
					return pV;
		}
		return 0;
	}

	// its C4 usable: charges, and none of its charges on a vehicle of the
	// players' (the detonator would set that one off too; said once a vehicle)
	bool C4Usable(CPlayer* pMe)
	{
		if (Charges(pMe) <= 0)
			return false;
		std::vector<Vec3> own;
		OwnCharges(pMe, own);
		IVehicle* pOurs = ChargeOnOurs(own, 0);
		static EntityId s_told = 0;
		if (pOurs && s_told != pOurs->GetEntityId())
		{
			s_told = pOurs->GetEntityId();
			Event("its C4 is held back: a charge of its sits on %s, a vehicle of the players'", pOurs->GetEntity()->GetName());
		}
		return !pOurs;
	}

	// the nearest one of its own (a player, a soldier of ours) within that
	// much of there (flat: on the map, whatever the height); 0: nobody
	IActor* FriendNear(CPlayer* pMe, const Vec3& at, float radius, bool flat = false)
	{
		IActor* pNearest = 0;
		float nearest = radius;
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (pActor == pMe)
				continue;
			if (pActor->IsPlayer())
			{
				if (!InGame(pActor))
					continue;
			}
			else
			{
				bool hostile = false;
				int alert = 0;
				if (pActor->GetHealth() <= 0 || pActor->GetEntity()->IsHidden() || !CoopAI::GetMirroredAI(pActor->GetEntityId(), hostile, alert) || hostile)
					continue;
			}
			const Vec3 p = pActor->GetEntity()->GetWorldPos();
			const float d = flat ? Dist2D(p, at) : p.GetDistance(at);
			if (d < nearest)
			{
				nearest = d;
				pNearest = pActor;
			}
		}
		return pNearest;
	}

	// one of its own by what it is about to blow up: it waits, and a player
	// is asked in the chat to step away (each game shows it in its own
	// language: GameRules' OnChatMessage); one line in 12 s, whoever it is
	void AskToStepAway(CPlayer* pMe, IActor* pFriend, IVehicle* pTarget, bool c4)
	{
		static float s_askedAt = -100.0f;
		static EntityId s_asked = 0;
		if (Now() - s_askedAt < 12.0f)
			return;
		s_askedAt = Now();
		s_asked = pFriend->GetEntityId();
		Event("waits: %s is %.0f m from %s, which it is about to blow up%s", pFriend->GetEntity()->GetName(),
			pFriend->GetEntity()->GetWorldPos().GetDistance(pTarget->GetEntity()->GetWorldPos()), pTarget->GetEntity()->GetName(),
			pFriend->IsPlayer() ? " (asks him to step away)" : "");
		CGameRules* pRules = g_pGame->GetGameRules();
		if (!pFriend->IsPlayer() || !pRules)
			return;
		string text;
		text.Format(c4 ? "%s, step away from the target: I'm about to set off the C4" : "%s, step away from the target: I'm about to fire a rocket at it",
			pFriend->GetEntity()->GetName());
		pRules->SendChatMessage(eChatToAll, pMe->GetEntityId(), 0, text.c_str());
	}

	// a LAW or C4 lying close by, for a vehicle it has nothing to destroy
	// with (the levels put them by what is to be destroyed: Harbor's AA
	// guns); Loot goes for it (s_heavy.fetch)
	void FetchHeavy(CPlayer* pMe, const Vec3& pos, IVehicle* pFor, bool c4Too)
	{
		static float s_lookAt = 0.0f;
		if (Now() < s_lookAt || Now() < s_fetchPauseUntil || s_bot.loot || s_chase)
			return;
		s_lookAt = Now() + 3.0f;
		IActor* pLead = FollowedLeader();
		if (pLead && Dist2D(pLead->GetEntity()->GetWorldPos(), pos) > 55.0f)
			return;
		const bool wantLaw = !ItemOf(pMe, "LAW");
		const bool wantC4 = c4Too && Charges(pMe) <= 0;
		if (!wantLaw && !wantC4)
			return;
		const float range = 50.0f;
		SEntityProximityQuery query;
		query.box = AABB(pos - Vec3(range, range, 8.0f), pos + Vec3(range, range, 8.0f));
		gEnv->pEntitySystem->QueryProximity(query);
		IItemSystem* pItems = g_pGame->GetIGameFramework()->GetIItemSystem();
		IEntity* pFound = 0;
		bool foundSettled = false;
		float best = range;
		for (int i = 0; i < query.nCount; ++i)
		{
			IEntity* pEntity = query.pEntities[i];
			if (!pEntity || LootGivenUp(pEntity->GetId()))
				continue;
			IItem* pItem = pItems->GetItem(pEntity->GetId());
			if (!pItem || pItem->GetOwnerId() || pEntity->IsHidden())
			{
				if (pItem)
					s_bot.lootSeen.erase(pEntity->GetId());
				continue;
			}
			// (lying with no owner a moment first, as FindLoot's: the LAW or
			// C4 the server gives the host comes here first with no owner)
			const bool settled = LootSettled(pEntity->GetId());
			const char* cls = pEntity->GetClass()->GetName();
			// (not the empty ones dropped by whoever fired them: they stay)
			IFireMode* pMode = FireModeOf(pItem);
			const bool law = wantLaw && !stricmp(cls, "LAW") && pMode && pMode->GetAmmoCount() > 0;
			const bool c4 = wantC4 && !stricmp(cls, "C4");
			if (!law && !c4)
				continue;
			const float d = Dist2D(pEntity->GetWorldPos(), pos);
			if (d < best && fabsf(pEntity->GetWorldPos().z - pos.z) < 6.0f)
			{
				best = d;
				pFound = pEntity;
				foundSettled = settled;
			}
		}
		// (the nearest not settled yet: looked at again in a moment)
		if (pFound && !foundSettled)
		{
			s_lookAt = Now() + 0.5f;
			return;
		}
		if (!pFound)
		{
			static EntityId s_toldFor = 0;
			if (s_toldFor != pFor->GetEntityId())
			{
				s_toldFor = pFor->GetEntityId();
				Event("nothing to destroy %s with (no rockets, no C4) and none lying within %.0f m", pFor->GetEntity()->GetName(), range);
			}
			return;
		}
		s_bot.loot = pFound->GetId();
		s_bot.lootClass = pFound->GetClass()->GetName();
		s_bot.lootSince = Now();
		s_bot.lootUses = 0;
		s_bot.lootNear = 1000.0f;
		s_heavy.fetch = pFound->GetId();
		Event("goes to pick up the %s %.0f m off, for %s", pFound->GetClass()->GetName(), best, pFor->GetEntity()->GetName());
	}

	void HeavyPhase(int phase)
	{
		if (CPlayer* pMe = LocalPlayer())
			CryLogAlways("[CoopAgent] explosives at %s: phase %d -> %d (rockets %d, C4 %d, in hand %s)", NameOf(s_heavy.target), s_heavy.phase, phase,
				Rockets(pMe), Charges(pMe), pMe->GetCurrentItem() ? pMe->GetCurrentItem()->GetEntity()->GetClass()->GetName() : "nothing");
		s_heavy.phase = phase;
		s_heavy.phaseAt = Now();
		s_heavy.steadySince = -1.0f;
		s_heavy.checkAt = 0.0f;
		s_heavy.clearAt = Now();
		s_heavy.waitSince = -1.0f;
		s_heavy.selectAt = 0.0f;
		s_heavy.pressedAt = -1.0f;
		s_heavy.spot.zero();
	}

	// the order it was given is done with
	void HeavyOrderDone()
	{
		s_heavy.ordered = false;
		s_heavy.orderKind = 0;
		s_heavy.orderTarget.clear();
	}

	// the job is over: the rifle back, nothing again for a while (a charge
	// planted stays remembered: set off later)
	void HeavyOver(CPlayer* pMe, float pause)
	{
		if ((s_heavy.phase == 12 || s_heavy.phase == 13) && s_heavy.pressedAt >= 0.0f)
		{
			s_heavy.plantedOn = s_heavy.target;
			s_heavy.plantedAt = Now();
		}
		s_heavy.jobKind = 0;
		s_heavy.phase = 0;
		s_heavy.nextAt = Now() + pause;
		s_heavy.waitSince = -1.0f;
		s_heavy.told = false;
		Fire(pMe, false);
		ChooseWeapon(pMe, true);
	}

	// a job left for something else (a revive, falling back, a ride, a
	// cutscene: Think got no further than that last frame): over at once,
	// the LAW away (a rocket still flying no longer follows its eyes to the
	// body it runs to)
	void HeavyLeft(CPlayer* pMe)
	{
		CryLogAlways("[CoopAgent] the %s at %s is over: it had something else to do", s_heavy.phase < 10 ? "LAW shot" : "C4", NameOf(s_heavy.target));
		HeavyOver(pMe, 3.0f);
	}

	// the next vehicle to destroy, and how: a shot from here with the LAW
	// (rockets enough, a clear line, far enough from it), going for a shot
	// at one an objective wants destroyed, or C4 on one that stands still.
	// The objective's first, an enemy's within its fight's reach after.
	// Nothing for it (no rockets, no C4): a LAW or C4 lying close by, when
	// no fight is on
	bool StartHeavy(CPlayer* pMe, const Vec3& pos, const Vec3& eye, bool quiet, bool walkOk)
	{
		// (a charge of its on a vehicle of the players': no detonator, so no
		// new charge either)
		const int charges = C4Usable(pMe) ? Charges(pMe) : 0;
		const int rockets = Rockets(pMe);
		IActor* pLead = FollowedLeader();
		const bool stays = s_bot.order == eO_Hold || s_bot.order == eO_Goto;
		const bool named = s_heavy.ordered && !s_heavy.orderTarget.empty();
		const int kind = s_heavy.ordered ? s_heavy.orderKind : 0;
		IVehicle* pBest = 0;
		int bestPhase = 0, bestIndex = 0;
		float bestScore = 1e9f;
		Vec3 bestAim(ZERO), bestImpact(ZERO);
		IVehicle* pNothingFor = 0;
		bool nothingForC4 = false;
		IVehicleIteratorPtr it = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pV = it->Next())
		{
			IEntity* pE = pV->GetEntity();
			if (Wrecked(pV) || pE->IsHidden() || HasPlayer(pV))
				continue;
			if (named && stricmp(pE->GetName(), s_heavy.orderTarget.c_str()))
				continue;
			const bool objective = ObjectiveTarget(pE->GetId()) != 0;
			const bool hostile = CrewHostile(pV);
			const bool told = named || (s_heavy.ordered && (objective || hostile));
			if (!named && !objective && !hostile)
				continue;
			std::map<EntityId, float>::const_iterator noLine = s_heavyNoLine.find(pE->GetId());
			if (!named && noLine != s_heavyNoLine.end() && Now() < noLine->second)
				continue;
			const Vec3 at = pE->GetWorldPos();
			const float d = at.GetDistance(pos);
			// (within its fight's reach and 100 m of the one it follows: past
			// 120 m from him it is put back next to him)
			const float leadD = pLead ? Dist2D(at, pLead->GetEntity()->GetWorldPos()) : Dist2D(at, pos);
			if (!named && (leadD > HEAVY_LEASH || d > (objective ? 200.0f : 150.0f)))
				continue;
			const SHeavyKind* pKind = HeavyKind(pV);
			const int need = RocketsFor(pV);
			const bool lawOk = rockets > 0 && kind != 2 && (rockets >= need || objective || told);
			// (C4 on an enemy's vehicle only for a tank or an APC it has no
			// rockets enough for: walking up to a jeep's gunner is no plan)
			const bool c4Ok = charges > 0 && kind != 1 && pKind->c4 && !Flies(pV) && StandsStill(pV) && !stays
				&& (objective || told || (pKind->rockets >= 2 && !lawOk));
			int index = 0;
			Vec3 aim(ZERO), impact(ZERO);
			const bool shot = lawOk && d >= LAW_NEAR && d <= 200.0f && LawShot(pMe, eye, pos, pV, index, aim, impact);
			// (a shot from afar before walking up to it with C4, in the open next
			// to it; no shot from anywhere on the way: C4 after all, phase 1)
			int phase = 0;
			if (shot)
				phase = 2;
			else if (lawOk && (objective || told) && !stays && walkOk)
				phase = 1;
			else if (c4Ok && walkOk)
				phase = 11;
			if (!phase)
			{
				if (!pNothingFor && (objective || told) && rockets == 0 && (charges == 0 || !pKind->c4))
				{
					pNothingFor = pV;
					nothingForC4 = pKind->c4 && !Flies(pV) && StandsStill(pV);
				}
				continue;
			}
			// the objective's first, then one it can shoot at from here, then
			// the helicopter (it hits hardest), then the nearest
			const float score = d + (objective || told ? 0.0f : 100.0f) - (phase == 2 ? 40.0f : 0.0f)
				- (!stricmp(pE->GetClass()->GetName(), "Asian_helicopter") ? 30.0f : 0.0f);
			if (score < bestScore)
			{
				bestScore = score;
				pBest = pV;
				bestPhase = phase;
				bestIndex = index;
				bestAim = aim;
				bestImpact = impact;
			}
		}
		if (!pBest)
		{
			if (pNothingFor && !stays && quiet)
				FetchHeavy(pMe, pos, pNothingFor, nothingForC4);
			return false;
		}
		IEntity* pE = pBest->GetEntity();
		const SObjTarget* pObj = ObjectiveTarget(pE->GetId());
		s_heavy.target = pE->GetId();
		s_heavy.fired = s_heavy.misses = s_heavy.tries = s_heavy.planted = 0;
		s_heavy.told = s_heavy.ordered;
		s_heavy.jobKind = kind;
		s_heavy.placeTries = 0;
		s_heavy.objective = pObj ? pObj->objective : string();
		HeavyPhase(bestPhase);
		s_heavy.aimIndex = bestIndex;
		s_heavy.aim = bestAim;
		s_heavy.impact = bestImpact;
		string why;
		if (pObj)
			why.Format("objective %s", pObj->objective.c_str());
		else if (s_heavy.ordered)
			why = "told to";
		else
			why = "its crew is the enemy's";
		Event("%s %s (%s, %s, %.0f m; %d rocket(s) for it, it has %d; %d C4)",
			bestPhase == 2 ? "fires the LAW at" : bestPhase == 1 ? "goes for a shot with the LAW at" : "goes to plant C4 on",
			pE->GetName(), pE->GetClass()->GetName(), why.c_str(), pE->GetWorldPos().GetDistance(pos), RocketsFor(pBest), rockets, charges);
		return true;
	}

	// a place to fire at it from: by the one it follows (as a rule he sees
	// it), else round it 35 and 55 m off - the nearest to it with a line to
	// the vehicle, out of the water, within reach of him. It went straight
	// for the AA gun from the warehouse with the LAW it picked up there and
	// got no nearer for a minute (the autotester's game, 2026-10-25)
	bool ShotPlace(CPlayer* pMe, const Vec3& pos, IVehicle* pVehicle, Vec3& place)
	{
		const Vec3 at = pVehicle->GetEntity()->GetWorldPos();
		const bool flies = Flies(pVehicle);
		Vec3 aims[2];
		VehicleAims(pVehicle, aims);
		IActor* pLead = FollowedLeader();
		std::vector<Vec3> tries;
		// (by him, 2 m to his side across the line to it - not his body in
		// the line; not where he stands higher than it: up on a stack, a roof,
		// a tower it arrives under him)
		if (pLead)
		{
			const Vec3 l = pLead->GetEntity()->GetWorldPos();
			if (l.z - pos.z < 1.2f)
			{
				Vec3 across(at.y - l.y, l.x - at.x, 0.0f);
				across = across.GetNormalizedSafe(Vec3(1, 0, 0));
				tries.push_back(l + across * 2.0f);
				tries.push_back(l - across * 2.0f);
			}
		}
		static const float s_radii[2] = { 35.0f, 55.0f };
		for (int r = 0; r < 2; ++r)
			for (int k = 0; k < 12; ++k)
			{
				const float a = k * gf_PI / 6.0f;
				Vec3 p(at.x + cos_tpl(a) * s_radii[r], at.y + sin_tpl(a) * s_radii[r], 0.0f);
				p.z = gEnv->p3DEngine->GetTerrainElevation(p.x, p.y);
				tries.push_back(p);
			}
		float best = 1e9f;
		for (size_t i = 0; i < tries.size(); ++i)
		{
			const Vec3& p = tries[i];
			if (pLead && Dist2D(p, pLead->GetEntity()->GetWorldPos()) > HEAVY_LEASH)
				continue;
			if ((flies && Dist2D(p, at) < FALL_FRIEND + 3.0f) || p.GetDistance(at) < LAW_NEAR + 3.0f || p.GetDistance(at) > 145.0f)
				continue;
			bool bad = false;
			for (size_t b = 0; b < s_badPlaces.size() && !bad; ++b)
				bad = s_badPlaces[b].target == pVehicle->GetEntityId() && Now() - s_badPlaces[b].when < 60.0f && Dist2D(s_badPlaces[b].at, p) < 4.0f;
			if (bad)
				continue;
			if (gEnv->p3DEngine->GetWaterLevel(&p) > p.z + 0.3f)
				continue;
			const Vec3 eye = p + Vec3(0, 0, 1.6f);
			bool ok = false;
			for (int k = 0; k < 2 && !ok; ++k)
			{
				Vec3 impact;
				ok = RocketReaches(pMe, eye, pVehicle, aims[k], impact) && impact.GetDistance(p) >= LAW_NEAR;
			}
			const float d = Dist2D(p, pos);
			if (ok && d < best)
			{
				best = d;
				place = p;
			}
		}
		return best < 1e9f;
	}

	// a point that far from the vehicle, on its side toward the one it
	// follows when that is away from the vehicle as well
	Vec3 AwayFrom(const Vec3& pos, const Vec3& at, float metres)
	{
		Vec3 away(pos.x - at.x, pos.y - at.y, 0.0f);
		away = away.GetNormalizedSafe(Vec3(0, 1, 0));
		if (IActor* pLead = FollowedLeader())
		{
			Vec3 toLead = pLead->GetEntity()->GetWorldPos() - at;
			toLead.z = 0.0f;
			toLead = toLead.GetNormalizedSafe(away);
			if (toLead.Dot(away) > -0.3f)
				away = (away + toLead).GetNormalizedSafe(away);
		}
		Vec3 spot = at + away * metres;
		spot.z = gEnv->p3DEngine->GetTerrainElevation(spot.x, spot.y);
		return spot;
	}

	// one step of it; true while busy with it (no other fight, no walking
	// after the leader meanwhile)
	bool HeavyStep(CPlayer* pMe, const Vec3& pos, const Vec3& eye, int thinkFrame)
	{
		const float now = Now();
		ScanObjectives();
		while (!s_ownBlasts.empty() && now - s_ownBlasts.front().at > 30.0f)
			s_ownBlasts.pop_front();
		s_heavy.steppedFrame = thinkFrame;
		// (an order given while a job ran: its time counts from when it may
		// be tried)
		if (s_heavy.phase != 0 && s_heavy.ordered)
			s_heavy.orderAt = now;
		if (s_heavy.phase == 0)
		{
			// told to set off its charge: that, whatever else (it may walk away
			// from it even told to stay)
			if (s_heavy.ordered && s_heavy.orderKind == 3)
			{
				IVehicle* pOn = s_heavy.plantedOn ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(s_heavy.plantedOn) : 0;
				HeavyOrderDone();
				if (!pOn || Wrecked(pOn) || HasPlayer(pOn) || !ChargesOn(pMe, pOn))
				{
					Event("no C4 of its to set off any more");
					s_heavy.plantedOn = 0;
					return false;
				}
				s_heavyNoLine.erase(s_heavy.plantedOn);
				s_heavy.target = s_heavy.plantedOn;
				s_heavy.told = true;
				s_heavy.jobKind = 2;
				s_heavy.objective.clear();
				HeavyPhase(14);
				Event("sets off the C4 on %s as told, from far enough", pOn->GetEntity()->GetName());
			}
		}
		if (s_heavy.phase == 0)
		{
			if (s_heavy.ordered && now - s_heavy.orderAt > 10.0f)
			{
				Event("no LAW shot nor C4 after all: %s", Rockets(pMe) + Charges(pMe) <= 0 ? "it has no rockets and no C4" : "no such vehicle of the enemy's in reach, or no shot at it");
				HeavyOrderDone();
			}
			if (pMe->GetLinkedVehicle() || pMe->IsSwimming() || pMe->ShouldSwim() || s_bot.cloakEscape)
				return false;
			// (the one it follows in a vehicle: it waits to be seated by it - a
			// shot from where it stands at most)
			IActor* pFollowed = FollowedLeader();
			const bool boardingNow = (pFollowed && pFollowed->GetLinkedVehicle()) || now - s_boardingAt < 1.0f;
			if (!s_heavy.ordered && (!s_bot.fireAtWill || now < s_heavy.nextAt))
				return false;
			if (now < s_heavy.scanAt || now < s_bot.reloadAt)
				return false;
			s_heavy.scanAt = now + 0.5f;
			if (COffHand* pOffHand = OffHand(pMe))
				if (pOffHand->GetOffHandState() != eOHS_INIT_STATE)
					return false;
			// a charge it planted, still there on the enemy's vehicle: set off
			// once far enough from it (not one of ours took that vehicle since,
			// not while told to do something else)
			IVehicle* pPlanted = s_heavy.plantedOn ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(s_heavy.plantedOn) : 0;
			if (s_heavy.plantedOn && (!pPlanted || Wrecked(pPlanted) || HasPlayer(pPlanted) || now - s_heavy.plantedAt > 180.0f || !ChargesOn(pMe, pPlanted)
				|| !(CrewHostile(pPlanted) || ObjectiveTarget(s_heavy.plantedOn))))
				s_heavy.plantedOn = 0;
			std::map<EntityId, float>::const_iterator plantedNoLine = s_heavy.plantedOn ? s_heavyNoLine.find(s_heavy.plantedOn) : s_heavyNoLine.end();
			const bool plantedWaits = plantedNoLine != s_heavyNoLine.end() && now < plantedNoLine->second;
			const bool toldOther = s_heavy.ordered && !(s_heavy.orderKind == 2 && pPlanted && !stricmp(s_heavy.orderTarget.c_str(), pPlanted->GetEntity()->GetName()));
			if (pPlanted && s_heavy.plantedOn && !plantedWaits && !toldOther && !boardingNow && s_bot.order != eO_Hold && s_bot.order != eO_Goto)
			{
				s_heavy.target = s_heavy.plantedOn;
				s_heavy.told = s_heavy.ordered;
				HeavyOrderDone();
				HeavyPhase(14);
				Event("back to the C4 on %s: sets it off from far enough", pPlanted->GetEntity()->GetName());
			}
			if (s_heavy.phase == 0)
			{
				// (a fetch only with no fight on: it walked to the LAW by the AA
				// gun not shooting back, the review)
				const bool quiet = now - s_bot.hitAt > 8.0f && !(s_bot.enemy && now - s_bot.enemySeenAt < 8.0f);
				// (no walk to a vehicle with a fight on here: it ended at once,
				// a pair of lines every few seconds)
				IActor* pNow = ActorOf(s_bot.enemy);
				const bool fightNow = now - s_bot.hitAt < 3.0f || (pNow && now - s_bot.enemySeenAt < 2.0f && !pNow->GetLinkedVehicle()
					&& pNow->GetEntity()->GetWorldPos().GetDistance(pos) < 40.0f);
				if (!StartHeavy(pMe, pos, eye, quiet && !boardingNow, !fightNow && !boardingNow))
					return false;
				HeavyOrderDone();
			}
		}
		IVehicle* pTarget = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(s_heavy.target);
		if (!pTarget || pTarget->GetEntity()->IsHidden() || HasPlayer(pTarget))
		{
			Event("%s is gone, or one of ours got in: no explosives at it", NameOf(s_heavy.target));
			if (s_heavy.plantedOn == s_heavy.target)
				s_heavy.plantedOn = 0;
			HeavyOver(pMe, 1.0f);
			return false;
		}
		const char* name = pTarget->GetEntity()->GetName();
		const string forObjective = s_heavy.objective.empty() ? string() : " (objective " + s_heavy.objective + ")";
		if (Wrecked(pTarget))
		{
			// (its rocket on the way or its charge set off: its own doing; the
			// host's word comes before the rocket's flight is over)
			if (s_heavy.fired && s_heavy.phase >= 3 && s_heavy.phase <= 5)
				Event("%s is destroyed: the LAW, %d rocket(s)%s", name, s_heavy.fired, forObjective.c_str());
			else if (s_heavy.planted && s_heavy.phase >= 14)
				Event("%s is destroyed: C4%s", name, forObjective.c_str());
			else
				Event("%s is destroyed", name);
			if (s_heavy.plantedOn == s_heavy.target)
				s_heavy.plantedOn = 0;
			HeavyOver(pMe, 1.0f);
			return false;
		}
		const Vec3 at = pTarget->GetEntity()->GetWorldPos();
		const float d = at.GetDistance(pos);
		const bool objective = ObjectiveTarget(s_heavy.target) != 0 || !s_heavy.objective.empty();
		// told to hold fire, to stay or to go somewhere since: over (not a
		// job it was told to do, for the fire; not the standing ones, for the
		// order)
		const bool walks = s_heavy.phase == 1 || s_heavy.phase == 11 || (s_heavy.phase == 14 && !s_heavy.told);
		if ((!s_bot.fireAtWill && !s_heavy.told) || ((s_bot.order == eO_Hold || s_bot.order == eO_Goto) && walks))
		{
			Event("no explosives at %s after all: %s", name, !s_bot.fireAtWill && !s_heavy.told ? "told to hold fire" : "told to stay or go elsewhere");
			HeavyOver(pMe, 3.0f);
			return false;
		}
		// far from the one it follows: back (past 120 m it is put next to him)
		IActor* pLead = FollowedLeader();
		if (walks && pLead && Dist2D(pLead->GetEntity()->GetWorldPos(), pos) > HEAVY_LEASH + 10.0f)
		{
			Event("leaves %s: %s is %.0f m off", name, pLead->GetEntity()->GetName(), Dist2D(pLead->GetEntity()->GetWorldPos(), pos));
			s_heavyNoLine[s_heavy.target] = now + 30.0f;
			if (s_heavy.phase == 1 && !s_heavy.spot.IsZero())
			{
				SBadPlace b = { s_heavy.target, s_heavy.spot, now };
				s_badPlaces.push_back(b);
			}
			HeavyOver(pMe, 2.0f);
			return false;
		}
		// shot at (not by that vehicle's crew: those are why it is here), or
		// an enemy close in sight: the fight first (on the way, waiting)
		IActor* pShooter = ActorOf(LastShooter(2.0f));
		const bool underFire = now - s_bot.hitAt < 2.0f && HitsWithin(3.0f) >= 2 && !(pShooter && pShooter->GetLinkedVehicle() == pTarget);
		IActor* pFoe = ActorOf(s_bot.enemy);
		const bool foeClose = pFoe && now - s_bot.enemySeenAt < 1.0f && pFoe->GetLinkedVehicle() != pTarget
			&& pFoe->GetEntity()->GetWorldPos().GetDistance(pos) < 30.0f;
		Fire(pMe, false);

		// ---- the LAW
		if (s_heavy.phase == 1)
		{
			if (underFire || foeClose || now - s_heavy.phaseAt > 60.0f)
			{
				Event("stops going for a shot at %s: %s", name, underFire ? "under fire" : foeClose ? "an enemy close" : "found none in a minute");
				if (!underFire && !foeClose)
				{
					s_heavyNoLine[s_heavy.target] = now + 30.0f;
					if (!s_heavy.spot.IsZero())
					{
						// (a place it never got to: another one next time)
						SBadPlace b = { s_heavy.target, s_heavy.spot, now };
						s_badPlaces.push_back(b);
					}
				}
				HeavyOver(pMe, underFire || foeClose ? 6.0f : 2.0f);
				return false;
			}
			if (now >= s_heavy.checkAt)
			{
				s_heavy.checkAt = now + 0.4f;
				if (d >= LAW_NEAR && d <= 150.0f && LawShot(pMe, eye, pos, pTarget, s_heavy.aimIndex, s_heavy.aim, s_heavy.impact))
				{
					Event("has a shot at %s from here (%.0f m)", name, d);
					HeavyPhase(2);
					return true;
				}
			}
			// too close for a shot: back from it, 22 m off (from a flying one, 30
			// m on the map: it comes down under it); farther: toward it
			const bool flies = Flies(pTarget);
			const bool tooClose = flies ? Dist2D(at, pos) < FALL_FRIEND + 3.0f : d < LAW_NEAR + 3.0f;
			if (s_heavy.spot.IsZero() && now >= s_heavy.selectAt)
			{
				// a place with a line to it (by the leader, round it), else back
				// from it when too close, else straight toward it (the search
				// again in 2 s)
				s_heavy.selectAt = now + 2.0f;
				Vec3 place;
				if (ShotPlace(pMe, pos, pTarget, place))
				{
					s_heavy.spot = place;
					Event("goes to %s for a shot at %s (%.0f m from it)", Vec(place).c_str(), name, place.GetDistance(at));
				}
				else if (tooClose)
					s_heavy.spot = AwayFrom(pos, at, flies ? 30.0f : 22.0f);
			}
			const bool back = !s_heavy.spot.IsZero();
			if (back ? MoveTo(pMe, s_heavy.spot, 0.6f, true, false, "") : MoveTo(pMe, at, flies ? 30.0f : 20.0f, true, false, ""))
			{
				// (there: a look from right here first, the last one was up to
				// 0.4 s ago; none: that place is remembered, another one next time)
				if (d >= LAW_NEAR && d <= 150.0f && LawShot(pMe, eye, pos, pTarget, s_heavy.aimIndex, s_heavy.aim, s_heavy.impact))
				{
					Event("has a shot at %s from here (%.0f m)", name, d);
					HeavyPhase(2);
					return true;
				}
				if (back)
				{
					SBadPlace b = { s_heavy.target, s_heavy.spot, now };
					s_badPlaces.push_back(b);
					while (s_badPlaces.size() > 16)
						s_badPlaces.erase(s_badPlaces.begin());
					// (another place, up to three a job, before C4)
					if (++s_heavy.placeTries < 3)
					{
						s_heavy.spot.zero();
						s_heavy.selectAt = 0.0f;
						return true;
					}
				}
				// there and no shot (a wall, the ground between): C4 when it can
				// (not told the LAW only)
				if (s_heavy.jobKind != 1 && C4Usable(pMe) && HeavyKind(pTarget)->c4 && !flies && StandsStill(pTarget))
				{
					Event("no shot at %s from %.0f m: plants C4 instead", name, d);
					HeavyPhase(11);
					return true;
				}
				Event("no shot at %s from %.0f m: leaves it a while", name, d);
				s_heavyNoLine[s_heavy.target] = now + 30.0f;
				HeavyOver(pMe, 2.0f);
				return false;
			}
			s_bot.doing.Format("going for a shot at %s with the LAW (%.0f m)", name, d);
			return true;
		}
		IItem* pLaw = s_heavy.phase >= 2 && s_heavy.phase <= 5 ? ItemOf(pMe, "LAW") : 0;
		if (s_heavy.phase == 2)
		{
			if (!pLaw || Rockets(pMe) <= 0 || now - s_heavy.phaseAt > 5.0f || underFire)
			{
				Event("no LAW shot at %s: %s", name, !pLaw || Rockets(pMe) <= 0 ? "no rockets" : underFire ? "under fire" : "it would not come out");
				HeavyOver(pMe, underFire ? 6.0f : 3.0f);
				return false;
			}
			s_ctl.moveDir.zero();
			LookAt(eye, s_heavy.aim, 4.0f);
			if (pMe->GetCurrentItem() != pLaw)
			{
				if (now >= s_heavy.selectAt)
				{
					pMe->SelectItemByName("LAW", true);
					s_heavy.selectAt = now + 1.5f;
				}
			}
			else if (!static_cast<CItem*>(pLaw)->IsBusy())
			{
				const int index = s_heavy.aimIndex;
				const Vec3 aim = s_heavy.aim, impact = s_heavy.impact;
				HeavyPhase(3);
				s_heavy.aimIndex = index;
				s_heavy.aim = aim;
				s_heavy.impact = impact;
			}
			s_bot.doing.Format("taking out the LAW for %s", name);
			return true;
		}
		if (s_heavy.phase == 3)
		{
			if (!pLaw || Rockets(pMe) <= 0)
			{
				Event("no rockets left for %s", name);
				HeavyOver(pMe, 2.0f);
				return false;
			}
			if (pMe->GetCurrentItem() != pLaw)
			{
				HeavyPhase(2);
				return true;
			}
			const bool waiting = s_heavy.waitSince >= 0.0f;
			const bool foeSeen = pFoe && now - s_bot.enemySeenAt < 1.0f && pFoe->GetLinkedVehicle() != pTarget
				&& pFoe->GetEntity()->GetWorldPos().GetDistance(pos) < 80.0f;
			if (underFire || (waiting && foeSeen))
			{
				if (waiting && !underFire)
					s_heavyNoLine[s_heavy.target] = now + 20.0f;
				Event("no LAW shot at %s for now: %s", name, underFire ? "under fire" : "an enemy in sight while it waits");
				HeavyOver(pMe, 6.0f);
				return false;
			}
			s_ctl.moveDir.zero();
			s_ctl.crouch = false;
			s_ctl.prone = false;
			s_bot.zoomWant = true;
			IFireMode* pMode = FireModeOf(pLaw);
			if (now >= s_heavy.checkAt)
			{
				s_heavy.checkAt = now + 0.2f;
				// the vehicle moves: the aim with it; a line from the eyes and
				// from where the rocket leaves the launcher
				int index = 0;
				Vec3 aim, impact;
				bool clear = LawShot(pMe, eye, pos, pTarget, index, aim, impact);
				if (clear && pMode)
				{
					const Vec3 muzzle = pMode->GetFiringPos(aim);
					Vec3 fromMuzzle;
					if (muzzle.GetDistance(eye) < 2.0f && !RocketReaches(pMe, muzzle, pTarget, aim, fromMuzzle))
						clear = false;
				}
				if (clear)
				{
					s_heavy.clearAt = now;
					s_heavy.aimIndex = index;
					s_heavy.aim = aim;
					s_heavy.impact = impact;
				}
				// nobody of its own close to where it goes off, nor by the
				// vehicle (it blows up), nor under a flying one (it comes down)
				IActor* pFriend = FriendNear(pMe, s_heavy.impact, LAW_FRIEND);
				if (!pFriend)
					pFriend = FriendNear(pMe, at, LAW_FRIEND);
				if (!pFriend && Flies(pTarget))
					pFriend = FriendNear(pMe, at, FALL_FRIEND, true);
				if (pFriend)
				{
					if (s_heavy.waitSince < 0.0f)
						s_heavy.waitSince = now;
					AskToStepAway(pMe, pFriend, pTarget, false);
				}
				else
					s_heavy.waitSince = -1.0f;
			}
			LookAt(eye, s_heavy.aim, 5.0f);
			if (s_heavy.waitSince >= 0.0f && now - s_heavy.waitSince > 30.0f)
			{
				Event("leaves %s for now: waited 30 s for its own to step away from it", name);
				s_heavyNoLine[s_heavy.target] = now + 30.0f;
				HeavyOver(pMe, 5.0f);
				return false;
			}
			if (now - s_heavy.clearAt > 2.0f || now - s_heavy.phaseAt > 45.0f)
			{
				Event("no shot at %s any more", name);
				s_heavyNoLine[s_heavy.target] = now + 10.0f;
				HeavyOver(pMe, 2.0f);
				return false;
			}
			float yaw, pitch;
			ViewAngles(pMe, yaw, pitch);
			const float off = fabsf(Wrap(s_ctl.yaw - yaw)) + fabsf(s_ctl.pitch - pitch);
			IWeapon* pWeapon = pLaw->GetIWeapon();
			// (in the sights: no spread; not coming in 2.5 s, without)
			const bool sights = (pWeapon->IsZoomed() && !pWeapon->IsZooming()) || now - s_heavy.phaseAt > 2.5f;
			const bool ready = s_heavy.waitSince < 0.0f && now - s_heavy.clearAt < 0.3f && off < 0.025f && sights && pMode && pMode->CanFire()
				&& !static_cast<CItem*>(pLaw)->IsBusy();
			if (!ready)
				s_heavy.steadySince = -1.0f;
			else if (s_heavy.steadySince < 0.0f)
				s_heavy.steadySince = now;
			else if (now - s_heavy.steadySince > 0.25f)
			{
				Fire(pMe, true);
				++s_heavy.fired;
				s_heavy.firedAt = now;
				s_heavy.flight = s_heavy.impact.GetDistance(eye) / 70.0f + 0.5f;
				Event("fires the LAW at %s (%.0f m, %d rocket(s) left after it)", name, s_heavy.impact.GetDistance(eye), Rockets(pMe) - 1);
				CryLogAlways("[CoopAgent] LAW fired at %s: aimed at %s, to hit at %s, from %s", name, Vec(s_heavy.aim).c_str(), Vec(s_heavy.impact).c_str(), Vec(eye).c_str());
				const int index = s_heavy.aimIndex;
				HeavyPhase(4);
				s_heavy.aimIndex = index;
				return true;
			}
			if (s_heavy.waitSince >= 0.0f)
				s_bot.doing.Format("waiting to fire the LAW at %s: one of its own is close to it", name);
			else
				s_bot.doing.Format("aiming the LAW at %s (%.0f m)", name, d);
			return true;
		}
		if (s_heavy.phase == 4)
		{
			// the rocket follows the eyes (the owner's view guides it while the
			// LAW is in hand): kept on the vehicle as it moves on
			s_ctl.moveDir.zero();
			s_bot.zoomWant = true;
			Vec3 aims[2];
			VehicleAims(pTarget, aims);
			LookAt(eye, aims[s_heavy.aimIndex & 1], 8.0f);
			if (now - s_heavy.phaseAt > s_heavy.flight)
				HeavyPhase(5);
			s_bot.doing.Format("guiding the rocket to %s", name);
			return true;
		}
		if (s_heavy.phase == 5)
		{
			s_ctl.moveDir.zero();
			s_bot.zoomWant = pLaw != 0;
			// (the host's word of its end comes a moment later; its blast at
			// the vehicle tells a hit - the damage never reaches this game)
			if (now - s_heavy.phaseAt < 1.5f)
				return true;
			const bool hit = OwnBlastAt(pTarget, s_heavy.firedAt);
			if (hit)
				++s_rocketsIn[s_heavy.target];
			else
				++s_heavy.misses;
			Event(hit ? "the rocket hit %s (%d more for it)" : "the rocket missed %s (%d more for it)", name, RocketsFor(pTarget));
			const int rockets = Rockets(pMe);
			// (a flying one going down fast: it falls, no rocket after it)
			pe_status_dynamics dyn;
			IPhysicalEntity* pPhys = pTarget->GetEntity()->GetPhysics();
			const bool falling = Flies(pTarget) && pPhys && pPhys->GetStatus(&dyn) && dyn.v.z < -4.0f;
			if (rockets > 0 && !falling && s_heavy.misses < 2 && s_heavy.fired < 5 && (rockets >= RocketsFor(pTarget) || objective || s_heavy.told))
			{
				HeavyPhase(pLaw && pMe->GetCurrentItem() == pLaw ? 3 : 2);
				return true;
			}
			if (s_heavy.misses >= 2)
				s_heavyNoLine[s_heavy.target] = now + 20.0f;
			HeavyOver(pMe, 2.0f);
			return false;
		}

		// ---- C4: its charges, and the nearest of them (from where it stands)
		std::vector<Vec3> charges;
		OwnCharges(pMe, charges);
		float nearest = -1.0f;
		for (size_t i = 0; i < charges.size(); ++i)
			if (nearest < 0.0f || charges[i].GetDistance(pos) < nearest)
				nearest = charges[i].GetDistance(pos);
		if (s_heavy.phase == 11)
		{
			if (!C4Usable(pMe) || !StandsStill(pTarget) || underFire || foeClose || now - s_heavy.phaseAt > 45.0f)
			{
				Event("no C4 on %s: %s (C4 %d, charges %d)", name, Charges(pMe) <= 0 ? "none left" : !StandsStill(pTarget) ? "it drives" : underFire ? "under fire on the way"
					: foeClose ? "an enemy close" : "could not get to it in 45 s", ItemOf(pMe, "C4") ? 1 : 0, Charges(pMe));
				if (now - s_heavy.phaseAt > 45.0f)
					s_heavyNoLine[s_heavy.target] = now + 30.0f;
				HeavyOver(pMe, underFire || foeClose ? 6.0f : 3.0f);
				return false;
			}
			Vec3 hull;
			if (HullPoint(pMe, pos, pTarget, hull) && Dist2D(hull, pos) < 1.9f)
			{
				HeavyPhase(12);
				s_heavy.spot = hull;
				return true;
			}
			MoveTo(pMe, at, 1.2f, d > 12.0f, false, "");
			s_bot.doing.Format("going to %s with C4 (%.0f m)", name, d);
			return true;
		}
		if (s_heavy.phase == 12 || s_heavy.phase == 13)
		{
			IItem* pC4 = ItemOf(pMe, "C4");
			s_ctl.moveDir.zero();
			Vec3 hull;
			if (HullPoint(pMe, pos, pTarget, hull))
				s_heavy.spot = hull;
			if (!s_heavy.spot.IsZero())
				LookAt(eye, s_heavy.spot, 5.0f);
			// a charge thrown: stuck on it a moment later? (the server sticks
			// it; the last one away, the game takes out the detonator itself)
			if (s_heavy.pressedAt >= 0.0f)
			{
				if (now - s_heavy.pressedAt < 1.2f)
				{
					s_bot.doing.Format("planting C4 on %s", name);
					return true;
				}
				s_heavy.pressedAt = -1.0f;
				const int on = ChargesOn(pMe, pTarget);
				if (on > s_heavy.planted)
				{
					s_heavy.planted = on;
					s_heavy.plantedOn = s_heavy.target;
					s_heavy.plantedAt = now;
					Event("planted C4 on %s (%d on it): away from it now", name, on);
					HeavyPhase(14);
					return true;
				}
				if (s_heavy.tries >= 3 || Charges(pMe) <= 0)
				{
					Event("no C4 on %s: it did not stick (%d tries, %d charges left)", name, s_heavy.tries, Charges(pMe));
					s_heavyNoLine[s_heavy.target] = now + 30.0f;
					HeavyOver(pMe, 3.0f);
					return false;
				}
				s_heavy.phase = 12;
				s_heavy.phaseAt = now;
			}
			if (!pC4 || Charges(pMe) <= 0 || now - s_heavy.phaseAt > 8.0f)
			{
				Event("no C4 on %s: %s (C4 %d, charges %d, %.1f s)", name, !pC4 || Charges(pMe) <= 0 ? "none left" : "it would not come out", pC4 ? 1 : 0, Charges(pMe),
					now - s_heavy.phaseAt);
				s_heavyNoLine[s_heavy.target] = now + 30.0f;
				HeavyOver(pMe, 3.0f);
				return false;
			}
			if (pMe->GetCurrentItem() != pC4 || static_cast<CItem*>(pC4)->IsBusy())
			{
				if (pMe->GetCurrentItem() != pC4 && now >= s_heavy.selectAt)
				{
					pMe->SelectItemByName("C4", true);
					s_heavy.selectAt = now + 1.5f;
				}
				s_heavy.phase = 12;
				s_bot.doing.Format("taking out C4 for %s", name);
				return true;
			}
			// (not one that drove off, nor from away from it)
			if (!StandsStill(pTarget) || s_heavy.spot.IsZero() || Dist2D(s_heavy.spot, pos) > 2.3f)
			{
				if (!StandsStill(pTarget))
				{
					Event("no C4 on %s: it drives", name);
					HeavyOver(pMe, 3.0f);
					return false;
				}
				HeavyPhase(11);
				return true;
			}
			// planting: looking at the hull, the key once
			s_heavy.phase = 13;
			float yaw, pitch;
			ViewAngles(pMe, yaw, pitch);
			const float off = fabsf(Wrap(s_ctl.yaw - yaw)) + fabsf(s_ctl.pitch - pitch);
			IFireMode* pMode = FireModeOf(pC4);
			if (!s_heavy.spot.IsZero() && off < 0.06f && pMode && pMode->CanFire())
			{
				Fire(pMe, true);
				s_heavy.pressedAt = now;
				++s_heavy.tries;
			}
			s_bot.doing.Format("planting C4 on %s", name);
			return true;
		}
		// (from here on: from its charges; none known any more - gone off,
		// or taken away - nothing to set off)
		const float fromCharges = nearest >= 0.0f ? nearest : d;
		if (s_heavy.phase == 14)
		{
			// away from it: 22 m from the vehicle, on the side of the one it
			// follows when that is away too; far enough from every charge
			if (s_heavy.spot.IsZero())
				s_heavy.spot = AwayFrom(pos, at, 22.0f);
			if (fromCharges >= C4_AWAY || (now - s_heavy.phaseAt > 25.0f && fromCharges >= C4_LEAST))
			{
				HeavyPhase(15);
				return true;
			}
			if (now - s_heavy.phaseAt > 40.0f)
			{
				Event("could not get far enough from the C4 on %s (%.0f m): later", name, fromCharges);
				s_heavyNoLine[s_heavy.target] = now + 20.0f;
				HeavyOver(pMe, 5.0f);
				return false;
			}
			MoveTo(pMe, s_heavy.spot, 1.5f, true, false, "");
			s_bot.doing.Format("getting away from the C4 on %s (%.0f m)", name, fromCharges);
			return true;
		}
		if (s_heavy.phase == 15)
		{
			s_ctl.moveDir.zero();
			// still far enough (the vehicle may have come closer)
			if (fromCharges < C4_LEAST)
			{
				HeavyPhase(14);
				return true;
			}
			// nobody of its own close to a charge or to the vehicle
			IActor* pFriend = FriendNear(pMe, at, C4_FRIEND);
			for (size_t i = 0; i < charges.size() && !pFriend; ++i)
				pFriend = FriendNear(pMe, charges[i], C4_FRIEND);
			if (pFriend)
			{
				if (s_heavy.waitSince < 0.0f)
					s_heavy.waitSince = now;
				AskToStepAway(pMe, pFriend, pTarget, true);
				s_heavy.phaseAt = now;    // (the detonator's time counts from when it may)
				if (foeClose || underFire || now - s_heavy.waitSince > 60.0f)
				{
					Event("leaves the C4 on %s for now: %s", name, foeClose || underFire ? "a fight on" : "waited a minute for its own to step away");
					s_heavyNoLine[s_heavy.target] = now + (foeClose || underFire ? 20.0f : 40.0f);
					HeavyOver(pMe, foeClose || underFire ? 6.0f : 10.0f);
					return false;
				}
				s_bot.doing.Format("waiting to set off the C4 on %s: one of its own is close to it", name);
				return true;
			}
			s_heavy.waitSince = -1.0f;
			// (the detonator sets off all of its charges: none of them on a
			// vehicle the players took)
			if (IVehicle* pOurs = ChargeOnOurs(charges, pTarget))
			{
				Event("does not set off its C4: a charge of its sits on %s, a vehicle of the players'", pOurs->GetEntity()->GetName());
				s_heavyNoLine[s_heavy.target] = now + 60.0f;
				HeavyOver(pMe, 10.0f);
				return false;
			}
			IItem* pDetonator = ItemOf(pMe, "Detonator");
			if (!pDetonator || now - s_heavy.phaseAt > 6.0f)
			{
				Event("cannot set off the C4 on %s: %s", name, pDetonator ? "the detonator would not come out" : "no detonator");
				s_heavyNoLine[s_heavy.target] = now + 20.0f;
				HeavyOver(pMe, 5.0f);
				return false;
			}
			if (pMe->GetCurrentItem() != pDetonator)
			{
				if (now >= s_heavy.selectAt)
				{
					pMe->SelectItemByName("Detonator", true);
					s_heavy.selectAt = now + 1.5f;
				}
			}
			else if (!static_cast<CItem*>(pDetonator)->IsBusy() && FireModeOf(pDetonator) && FireModeOf(pDetonator)->CanFire())
			{
				Fire(pMe, true);
				Event("sets off the C4 on %s (%.0f m off)", name, fromCharges);
				HeavyPhase(16);
				return true;
			}
			s_bot.doing.Format("setting off the C4 on %s", name);
			return true;
		}
		if (s_heavy.phase == 16)
		{
			s_ctl.moveDir.zero();
			if (now - s_heavy.phaseAt > 2.5f)
			{
				Event("the C4 went off: %s still stands", name);
				s_heavy.plantedOn = 0;
				HeavyOver(pMe, 3.0f);
				return false;
			}
			return true;
		}
		HeavyOver(pMe, 1.0f);
		return false;
	}

	// ------------------------------------------------------------------
	// the leader up on something it cannot walk onto: a hut's roof, a van's,
	// a container, a building he got onto with a strength jump. It went for
	// his feet: the host's way ended with a step 3 m up the hut's wall, its own
	// squares saw only the ground under the roof; round the hut and to and fro
	// along its wall, no climb (LedgeAhead looks 2.8 m up at most and never at
	// a vehicle) - the user's game of 2026-10-26, Nomad on the forest
	// village's canopy 3-4 m up: "he tries to get to me from below and
	// thrashes about". Now: a take-off below an edge of what he stands on and
	// up with the strength jump (it lifts the feet 4.7 m); stairs or a ramp up
	// there: the walk as before; no edge it can climb, or a fight on: a spot
	// below in his sight, and it stands there
	const float UP_ENTER = 1.4f, UP_LEAVE = 1.0f;
	bool SolidBetween(const Vec3& a, const Vec3& b, IPhysicalEntity** pSkip, int nSkip, int mode);
	struct SUp
	{
		bool on;                // he is up there
		bool haveTakeoff, haveHold, climbing, over;
		float seenAt;           // he stood on it last then (on his hops up there the state stays a moment)
		float searchedAt;       // the edges looked at then
		float walkUntil;        // a walk up to him found: followed as ever till then
		float rise;             // the edge over the take-off
		Vec3 feet;              // where he stood when it looked
		Vec3 takeoff, dir, edge, hold;
		string what;            // what he stands on (the log)
		string told;            // what it said of it last
		std::vector<std::pair<Vec3, float> > bad;   // take-offs and spots that did not work, then
		Vec3 wayGoal, wayEnd;   // the host's last way: to where, its point before that (OnPath; the follow uses it up)
		float wayAt;
		SUp(): on(false), haveTakeoff(false), haveHold(false), climbing(false), over(false), seenAt(-100), searchedAt(-100), walkUntil(-100), rise(0),
			feet(ZERO), takeoff(ZERO), dir(ZERO), edge(ZERO), hold(ZERO), wayGoal(ZERO), wayEnd(ZERO), wayAt(-100) {}
	} s_up;

	bool UpBad(const Vec3& at)
	{
		for (size_t i = 0; i < s_up.bad.size(); ++i)
			if (Now() - s_up.bad[i].second < 60.0f && Dist2D(at, s_up.bad[i].first) < 2.0f)
				return true;
		return false;
	}

	void UpBadAdd(const Vec3& at)
	{
		s_up.bad.push_back(std::make_pair(at, Now()));
		while (s_up.bad.size() > 8)
			s_up.bad.erase(s_up.bad.begin());
	}

	// what one stands on: a ray from the feet down (the level, vehicles);
	// false: nothing within a metre (in the air)
	bool StandsOn(IActor* pActor, IPhysicalEntity* pAlsoSkip, ray_hit& hit)
	{
		IPhysicalEntity* skip[3];
		int n = 0;
		if (IPhysicalEntity* p = pActor->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (pAlsoSkip)
			skip[n++] = pAlsoSkip;
		if (s_heldPhys)
			skip[n++] = s_heldPhys;
		return gEnv->pPhysicalWorld->RayWorldIntersection(pActor->GetEntity()->GetWorldPos() + Vec3(0, 0, 0.4f), Vec3(0, 0, -1.2f),
			ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid, WALK_GEOM, &hit, 1, skip, n) > 0;
	}

	// it stands up on something too, no ground (a roof, a van): a metre and
	// more over the terrain there
	bool UpOnSomething(CPlayer* pMe, IActor* pOther, const Vec3& pos)
	{
		ray_hit mine;
		return StandsOn(pMe, pOther->GetEntity()->GetPhysics(), mine) && !mine.bTerrain
			&& pos.z - gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y) >= 1.0f;
	}

	// he stands up on something that is no ground (not a bank, a hill: those
	// MoveTo climbs), nothing over him (not upstairs indoors: the stairs are
	// the way), a vehicle only one parked on land with nobody in it, it is
	// not up there with him, and the host's way does not walk up to him
	bool LeaderUp(CPlayer* pMe, const Vec3& pos, IActor* pLeader)
	{
		const float now = Now();
		const Vec3 feet = pLeader->GetEntity()->GetWorldPos();
		if (pLeader->GetLinkedVehicle() || pMe->GetLinkedVehicle() || Dist2D(feet, pos) > (s_up.on ? 24.0f : 20.0f)
			|| feet.z - pos.z < (s_up.on ? UP_LEAVE : UP_ENTER))
			return false;
		ray_hit under;
		if (!StandsOn(pLeader, pMe->GetEntity()->GetPhysics(), under))
			return s_up.on && now - s_up.seenAt < 1.5f;
		if (under.bTerrain || (under.pCollider && under.pCollider->GetType() == PE_ARTICULATED)
			|| feet.z - gEnv->p3DEngine->GetTerrainElevation(feet.x, feet.y) < 1.0f)
			return false;
		IEntity* pUnder = under.pCollider ? gEnv->pEntitySystem->GetEntityFromPhysics(under.pCollider) : 0;
		IVehicle* pCar = pUnder ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(pUnder->GetId()) : 0;
		if (pCar)
		{
			IVehicleMovement* pMovement = pCar->GetMovement();
			if (!pMovement || (pMovement->GetMovementType() != IVehicleMovement::eVMT_Land && pMovement->GetMovementType() != IVehicleMovement::eVMT_Amphibious)
				|| !StandsStill(pCar) || Wrecked(pCar) || CrewHostile(pCar) || HasPlayer(pCar))
				return false;
		}
		ray_hit over;
		if (gEnv->pPhysicalWorld->RayWorldIntersection(feet + Vec3(0, 0, 2.0f), Vec3(0, 0, 6.0f), ent_static, WALK_GEOM, &over, 1) > 0)
			return false;
		// (up there with him: a hut is one brush, floor, walls and roof - the
		// same thing under both says nothing)
		if (Dist2D(pos, feet) <= 8.0f && UpOnSomething(pMe, pLeader, pos))
			return false;
		// (the host's way walks up to him: stairs, a ramp)
		if (now - s_up.wayAt < 12.0f && Dist2D(s_up.wayGoal, feet) < 1.5f && fabsf(s_up.wayEnd.z - feet.z) < 1.0f && Dist2D(s_up.wayEnd, feet) < 3.0f)
			return false;
		s_up.seenAt = now;
		s_up.what = pCar ? string(pCar->GetEntity()->GetName()) : under.pCollider && under.pCollider->GetType() == PE_STATIC ? string("something static")
			: pUnder ? string(pUnder->GetName()) : string("something");
		return true;
	}

	// how it gets up to him: 0 no way it knows, 1 a climb (the nearest and
	// lowest edge of what he stands on with the ground below it at its own
	// height: takeoff, dir to the edge, rise, over: an eave over the
	// take-off), 2 a walk (his floor goes down to its own in steps it takes:
	// stairs, a ramp, a roof's low side)
	int FindWayUp(CPlayer* pMe, const Vec3& pos, IActor* pLeader)
	{
		const Vec3 feet = pLeader->GetEntity()->GetWorldPos();
		IPhysicalEntity* skip[2];
		int n = 0;
		if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (IPhysicalEntity* p = pLeader->GetEntity()->GetPhysics())
			skip[n++] = p;
		const int ents = ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid;
		const float toMe = atan2f(pos.y - feet.y, pos.x - feet.x);
		float best = 1e9f;
		int found = 0;
		for (int k = 0; k < 16; ++k)
		{
			// (the way toward it first, then to either side)
			const float a = toMe + ((k & 1) ? 1.0f : -1.0f) * (float)((k + 1) / 2) * gf_PI2 / 16.0f;
			const Vec3 d(cosf(a), sinf(a), 0.0f);
			Vec3 last = feet;
			for (int s = 1; s <= 24; ++s)
			{
				const Vec3 at = feet + d * (0.5f * (float)s);
				const float top = last.z + 1.5f;
				ray_hit hit;
				if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, top), Vec3(0, 0, pos.z - 2.0f - top), ents, WALK_GEOM, &hit, 1, skip, n))
					break;
				const float dz = hit.pt.z - last.z;
				if (dz > 0.5f)
					break;          // (a wall, a parapet)
				if (dz >= -0.5f)
				{
					// (still his floor, a slope, a stair: down at its own height,
					// a walk)
					last = hit.pt;
					if (fabsf(last.z - pos.z) < 0.6f)
						return 2;
					continue;
				}
				if (dz > -1.0f)
					break;          // (a step down to another level: not this way)
				// an edge; the ground below it about at its own height, out of
				// the water
				const Vec3 g = hit.pt;
				const float rise = last.z - g.z;
				const float water = gEnv->p3DEngine->GetWaterLevel(&g);
				if (fabsf(g.z - pos.z) > 1.0f || hit.n.z < 0.7f || rise < 1.0f || (water > WATER_LEVEL_UNKNOWN && water > g.z + 0.3f))
					break;
				// the edge's lip (a ray at its height back toward him) and a wall
				// under it (at the waist); no wall under the lip, or one well
				// back from it: an eave, a canopy on posts
				ray_hit lip, face;
				const bool haveLip = gEnv->pPhysicalWorld->RayWorldIntersection(g + Vec3(0, 0, rise - 0.25f), -d * 1.0f, ents, WALK_GEOM, &lip, 1, skip, n) > 0;
				const bool haveFace = gEnv->pPhysicalWorld->RayWorldIntersection(g + Vec3(0, 0, 1.0f), -d * 1.5f, ents, WALK_GEOM, &face, 1, skip, n) > 0;
				const float lipDist = haveLip ? lip.dist : 0.25f;
				const bool eave = !haveFace || face.dist - lipDist > 0.35f;
				// (the jump lifts the feet 4.7 m; on over an eave it has less of it)
				if (rise > (eave ? 3.6f : 4.0f))
					break;
				// the take-off 0.6 m out from the lip, room over its head there
				// and a little toward it (it goes straight up), room for it on top
				Vec3 off(ZERO);
				bool ok = false;
				for (int o = 0; o < 3 && !ok; ++o)
				{
					const Vec3 q = g + d * (0.6f - lipDist + 0.5f * (float)o);
					ray_hit gr;
					if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(q.x, q.y, g.z + 1.0f), Vec3(0, 0, -2.0f), ents, WALK_GEOM, &gr, 1, skip, n)
						|| fabsf(gr.pt.z - g.z) > 0.4f)
						break;
					const float up = last.z - gr.pt.z;
					ok = up <= (eave ? 3.6f : 4.0f) && HeadRoom(pMe, gr.pt, up + 0.3f) && HeadRoom(pMe, gr.pt - d * 0.45f, up + 0.5f);
					if (ok)
						off = gr.pt;
				}
				if (!ok)
					break;
				ray_hit room;
				if (gEnv->pPhysicalWorld->RayWorldIntersection(last + Vec3(0, 0, 0.1f), Vec3(0, 0, 1.9f), ents, WALK_GEOM, &room, 1, skip, n))
					break;
				primitives::sphere ball;
				ball.center = off + Vec3(0, 0, 1.0f);
				ball.r = 0.3f;
				if (gEnv->pPhysicalWorld->PrimitiveWorldIntersection(ball.type, &ball, Vec3(ZERO), ents, 0, 0, WALK_GEOM, 0, 0, 0, skip, n) > 0.0f || UpBad(off))
					break;
				const float score = Dist2D(pos, off) + 2.0f * rise;
				if (score < best)
				{
					best = score;
					found = 1;
					s_up.takeoff = off;
					s_up.dir = -d;
					s_up.edge = last;
					s_up.rise = last.z - off.z;
					s_up.over = eave;
				}
				break;
			}
		}
		return found;
	}

	// a spot below him in his sight, out from under what he stands on, 4-11 m
	// from him (6 m best), near where it is now - where it stands, when that
	// is one; none: where it stands
	void FindHold(CPlayer* pMe, const Vec3& pos, IActor* pLeader)
	{
		const Vec3 feet = pLeader->GetEntity()->GetWorldPos();
		IPhysicalEntity* skip[2];
		int n = 0;
		if (IPhysicalEntity* p = pMe->GetEntity()->GetPhysics())
			skip[n++] = p;
		if (IPhysicalEntity* p = pLeader->GetEntity()->GetPhysics())
			skip[n++] = p;
		s_up.haveHold = true;
		s_up.hold = pos;
		const float here = Dist2D(pos, feet);
		if (here >= 3.0f && here <= 12.0f && HeadRoom(pMe, pos, 0.5f) && !SolidBetween(pos + Vec3(0, 0, 1.6f), feet + Vec3(0, 0, 1.2f), skip, n, eT_See))
			return;
		const int ents = ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid;
		static const float s_rings[] = { 4.0f, 6.0f, 8.0f, 11.0f };
		float best = 1e9f;
		for (int r = 0; r < 4; ++r)
			for (int k = 0; k < 16; ++k)
			{
				const float a = (float)k * gf_PI2 / 16.0f;
				const Vec3 at = feet + Vec3(cosf(a), sinf(a), 0.0f) * s_rings[r];
				ray_hit hit;
				if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, feet.z + 1.0f), Vec3(0, 0, pos.z - 3.0f - feet.z), ents, WALK_GEOM, &hit, 1, skip, n))
					continue;
				const float water = gEnv->p3DEngine->GetWaterLevel(&hit.pt);
				if (hit.pt.z > feet.z - 1.0f || fabsf(hit.pt.z - pos.z) > 1.5f || hit.n.z < 0.7f || !HeadRoom(pMe, hit.pt, 0.5f)
					|| (water > WATER_LEVEL_UNKNOWN && water > hit.pt.z + 0.3f))
					continue;
				const float score = Dist2D(pos, hit.pt) + 1.5f * fabsf(s_rings[r] - 6.0f)
					+ (SolidBetween(hit.pt + Vec3(0, 0, 1.6f), feet + Vec3(0, 0, 1.2f), skip, n, eT_See) ? 8.0f : 0.0f) + (UpBad(hit.pt) ? 100.0f : 0.0f);
				if (score < best)
				{
					best = score;
					s_up.hold = hit.pt;
				}
			}
	}

	// it up on something, he down on the ground: off the edge toward him
	// (its squares never step down more than half a metre)
	bool DropToHim(CPlayer* pMe, const Vec3& pos, IActor* pLeader, bool aiming)
	{
		const Vec3 feet = pLeader->GetEntity()->GetWorldPos();
		// (a way down not taken in 8 s - a railing at the edge, a wall: the
		// follow as before a while)
		static float s_since = -100.0f, s_seen = -100.0f, s_offUntil = -100.0f;
		if (Now() < s_offUntil)
			return false;
		const bool threatened = Now() - s_bot.hitAt < 6.0f || s_bot.retreating || (s_bot.enemy && Now() - s_bot.enemySeenAt < 8.0f);
		if (pMe->GetLinkedVehicle() || pLeader->GetLinkedVehicle() || pos.z - feet.z < 1.2f || Dist2D(pos, feet) > 25.0f || s_bot.climbUntil > 0.0f
			|| threatened || !UpOnSomething(pMe, pLeader, pos) || feet.z - gEnv->p3DEngine->GetTerrainElevation(feet.x, feet.y) > 1.0f)
			return false;
		if (Now() - s_seen > 1.0f)
			s_since = Now();
		s_seen = Now();
		if (Now() - s_since > 8.0f)
		{
			Event("no way down off what it stands on to %s: follows him as it can", pLeader->GetEntity()->GetName());
			s_offUntil = Now() + 20.0f;
			return false;
		}
		IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics();
		const int ents = ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid;
		Vec3 toHim = feet - pos;
		toHim.z = 0.0f;
		toHim.NormalizeSafe(Vec3(0, 1, 0));
		static const float s_turns[] = { 0.0f, 0.52f, -0.52f, 1.05f, -1.05f };
		for (int k = 0; k < 5; ++k)
		{
			const float c = cosf(s_turns[k]), sn = sinf(s_turns[k]);
			const Vec3 d(toHim.x * c - toHim.y * sn, toHim.x * sn + toHim.y * c, 0.0f);
			float floorZ = pos.z;
			for (int s = 1; s <= 16; ++s)
			{
				const Vec3 at = pos + d * (0.5f * (float)s);
				ray_hit hit;
				if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, floorZ + 1.0f), Vec3(0, 0, -6.0f), ents, WALK_GEOM, &hit, 1, &pSelf, pSelf ? 1 : 0))
					break;
				const float dz = hit.pt.z - floorZ;
				if (dz > 0.45f)
					break;
				if (dz >= -0.45f)
				{
					floorZ = hit.pt.z;
					// (stairs, a ramp down to him that way: its squares walk it)
					if (fabsf(floorZ - feet.z) < 0.5f)
						return false;
					continue;
				}
				// (no deeper than 3.2 m: the fall hurts from 8 m/s on)
				const float water = gEnv->p3DEngine->GetWaterLevel(&hit.pt);
				if (dz < -3.2f || fabsf(hit.pt.z - feet.z) > 1.5f || (water > WATER_LEVEL_UNKNOWN && water > hit.pt.z + 0.3f)
					|| !ClearWay(pMe, pos, Vec3(at.x, at.y, pos.z)))
					break;
				// the edge: walk on off it
				static float s_toldAt = -100.0f;
				if (Now() - s_toldAt > 10.0f)
				{
					Event("down off what it stands on to %s (%.1f m)", pLeader->GetEntity()->GetName(), -dz);
					s_toldAt = Now();
				}
				s_ctl.moveDir = d;
				if (!aiming)
				{
					s_ctl.look = true;
					s_ctl.yaw = Yaw(d);
					s_ctl.pitch = 0.0f;
					s_ctl.turnRate = 4.0f;
				}
				s_bot.doing.Format("down off what it stands on to %s", pLeader->GetEntity()->GetName());
				s_bot.progAt = Now();
				return true;
			}
		}
		return false;
	}

	// ladders (the use key's: a surface of mat_ladder). It stood under a
	// watchtower its leader had climbed: the roof over him made LeaderUp say
	// no, the host's navigation has no ladder links (the user's game of
	// 2026-11-03). Now it climbs after him, and down again after him
	struct SLadder
	{
		Vec3 top, bottom, orient, up;   // IsLadderUsable's (the climber faces -orient, off its top toward -orient)
		float floorZ;                   // the floor off its top (-1e9: none)
		SLadder(): top(ZERO), bottom(ZERO), orient(0, 1, 0), up(0, 0, 1), floorZ(-1e9f) {}
	};
	struct SLadderGo
	{
		int phase;              // 0 none, 1 walking to it, 2 the grab asked, 3 on it, 4 stepping off its top, 5 onto the floor off its top
		bool up;                // the way on it
		bool turned;            // turned back on it once (no climb the first way)
		SLadder l;
		Vec3 stand;             // where it takes hold of it
		float phaseAt, z, zAt, seenAt, lookAt, best, bestAt;
		int tries, walkFrame;
		EntityId leader;        // the one it goes after (0: a ladder it did not mean to take)
		std::vector<SLadder> known;                 // the ones the leader climbed (his copy here has their sums)
		std::vector<std::pair<Vec3, float> > bad;   // ladders (their tops) that did not work, then
		SLadderGo(): phase(0), up(true), turned(false), stand(ZERO), phaseAt(0), z(0), zAt(0), seenAt(-100), lookAt(-100), best(1e9f), bestAt(0), tries(0), walkFrame(-10), leader(0) {}
	} s_ladder;

	const SPlayerStats* PlayerStats(IActor* pActor)
	{
		if (!pActor || strcmp(static_cast<CActor*>(pActor)->GetActorClass(), CPlayer::GetActorClassType()))
			return 0;
		return static_cast<const SPlayerStats*>(static_cast<CPlayer*>(pActor)->GetActorStats());
	}

	int LadderSurface()
	{
		static int s_id = -1;
		if (s_id == -1)
		{
			ISurfaceType* pType = gEnv->p3DEngine->GetMaterialManager()->GetSurfaceTypeManager()->GetSurfaceTypeByName("mat_ladder");
			s_id = pType ? (int)pType->GetId() : -2;
		}
		return s_id;
	}

	// the floor one steps off its top onto (under top - orient: its own box,
	// rays only meet it, left out)
	float LadderFloor(const SLadder& l)
	{
		const Vec3 off = l.top - l.orient * 0.9f;
		Vec3 from(off.x, off.y, l.top.z + 0.5f);
		for (int i = 0; i < 3; ++i)
		{
			ray_hit hit;
			if (!gEnv->pPhysicalWorld->RayWorldIntersection(from, Vec3(0, 0, l.top.z - 3.5f - from.z), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
				rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1))
				return -1e9f;
			if (hit.surface_idx != LadderSurface())
				return hit.pt.z;
			from.z = hit.pt.z - 0.05f;
		}
		return -1e9f;
	}

	// the ground under a place (by a ladder's foot)
	float GroundUnder(const Vec3& at, float fallback)
	{
		ray_hit hit;
		if (gEnv->pPhysicalWorld->RayWorldIntersection(at + Vec3(0, 0, 1.0f), Vec3(0, 0, -4.0f), ent_static | ent_terrain, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)
			&& hit.surface_idx != LadderSurface())
			return hit.pt.z;
		return fallback;
	}

	Vec3 LadderFloorAt(const SLadder& l)
	{
		const Vec3 off = l.top - l.orient * 0.9f;
		return Vec3(off.x, off.y, l.floorZ);
	}

	// the ladders round a place: every part of a thing there whose surface is
	// mat_ladder (a watchtower's ladder is a part of the tower's brush, a box
	// only rays meet), with IsLadderUsable's sums - the use key's own
	void LaddersNear(const Vec3& at, float r, float below, float above, std::vector<SLadder>& out)
	{
		out.clear();
		const int id = LadderSurface();
		if (id < 0)
			return;
		IPhysicalEntity** list = 0;
		const int n = gEnv->pPhysicalWorld->GetEntitiesInBox(at - Vec3(r, r, below), at + Vec3(r, r, above), list, ent_static | ent_rigid | ent_sleeping_rigid);
		// (copied: the rays below may make another list)
		std::vector<IPhysicalEntity*> things(list, list + max(n, 0));
		for (size_t e = 0; e < things.size(); ++e)
		{
			IPhysicalEntity* pThing = things[e];
			Matrix34 thingTM;
			pe_status_pos where;
			where.pMtx3x4 = &thingTM;
			if (!pThing->GetStatus(&where))
				continue;
			pe_status_nparts nparts;
			const int parts = pThing->GetStatus(&nparts);
			for (int i = 0; i < parts && i < 512; ++i)
			{
				Matrix34 partTM;
				pe_params_part part;
				part.ipart = i;
				part.pMtx3x4 = &partTM;
				if (!pThing->GetParams(&part) || !part.pPhysGeom || !part.pPhysGeom->pGeom)
					continue;
				const int* pMap = !is_unused(part.pMatMapping) && part.pMatMapping ? part.pMatMapping : part.pPhysGeom->pMatMapping;
				const int nMap = !is_unused(part.pMatMapping) && part.pMatMapping ? part.nMats : part.pPhysGeom->nMats;
				int surface = part.pPhysGeom->surface_idx;
				if (pMap && surface >= 0 && surface < nMap)
					surface = pMap[surface];
				// (a mesh of several surfaces, mat_ladder one of them: a ray at it
				// from the climber's side says whether it is the ladder's part)
				bool mixed = false;
				if (surface != id && pMap)
					for (int k = 0; k < nMap && !mixed; ++k)
						mixed = pMap[k] == id;
				if (surface != id && !mixed)
					continue;
				IStatObj* pObj = (IStatObj*)part.pPhysGeom->pGeom->GetForeignData(0);
				if (!pObj)
					continue;
				const Matrix34 tm = thingTM * partTM;
				SLadder l;
				l.orient = tm.GetColumn1().GetNormalizedSafe(Vec3(0, 1, 0));
				l.up = tm.GetColumn2().GetNormalizedSafe(Vec3(0, 0, 1));
				if (l.up.z < 0.85f)
					continue;
				const AABB box = pObj->GetAABB();
				l.bottom = tm.GetTranslation() + 0.5f * l.orient;
				l.top = l.bottom + l.up * (box.max.z - box.min.z);
				if (mixed)
				{
					ray_hit hit;
					const Vec3 from = tm.GetTranslation() + l.orient * 1.5f + l.up * 1.2f;
					if (!gEnv->pPhysicalWorld->RayWorldIntersection(from, -l.orient * 2.0f, ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)
						|| hit.pCollider != pThing || hit.partid != part.partid || hit.surface_idx != id)
						continue;
				}
				bool twice = false;
				for (size_t k = 0; k < out.size() && !twice; ++k)
					twice = out[k].top.GetDistance(l.top) < 0.1f;
				if (twice)
					continue;
				l.floorZ = LadderFloor(l);
				out.push_back(l);
			}
		}
	}

	bool LadderBad(const SLadder& l)
	{
		for (size_t i = 0; i < s_ladder.bad.size(); ++i)
			if (Now() - s_ladder.bad[i].second < 60.0f && s_ladder.bad[i].first.GetDistance(l.top) < 0.5f)
				return true;
		return false;
	}

	// the ladders by a place: found there, and the ones the leader climbed
	void LaddersBy(const Vec3& at, float r, float below, float above, std::vector<SLadder>& out)
	{
		LaddersNear(at, r, below, above, out);
		for (size_t i = 0; i < s_ladder.known.size(); ++i)
		{
			const SLadder& k = s_ladder.known[i];
			bool twice = false;
			for (size_t j = 0; j < out.size() && !twice; ++j)
				twice = out[j].top.GetDistance(k.top) < 0.3f;
			if (!twice && Dist2D(k.top, at) <= r)
				out.push_back(k);
		}
	}

	// the ladder the leader climbs: his copy here has its sums from the
	// server's ClGrabOnLadder (the use key's own, exact)
	void LadderWatch(CPlayer* pMe, IActor* pLeader)
	{
		const SPlayerStats* pHis = pLeader && pLeader != pMe ? PlayerStats(pLeader) : 0;
		if (!pHis || !pHis->isOnLadder)
			return;
		for (size_t i = 0; i < s_ladder.known.size(); ++i)
			if (s_ladder.known[i].top.GetDistance(pHis->ladderTop) < 0.3f)
				return;
		SLadder l;
		l.top = pHis->ladderTop;
		l.bottom = pHis->ladderBottom;
		l.orient = pHis->ladderOrientation;
		l.up = (l.top - l.bottom).GetNormalizedSafe(Vec3(0, 0, 1));
		l.floorZ = LadderFloor(l);
		s_ladder.known.push_back(l);
		if (s_ladder.known.size() > 32)
			s_ladder.known.erase(s_ladder.known.begin());
		CryLogAlways("[CoopAgent] %s climbs a ladder (its foot %.1f %.1f %.1f, its top %.1f, the floor off it %.1f): noted", pLeader->GetEntity()->GetName(),
			l.bottom.x, l.bottom.y, l.bottom.z, l.top.z, l.floorZ);
	}

	// he is on the ladder of its trip (or stepping off its top)
	bool LeaderOnIt(IActor* pLeader)
	{
		const SPlayerStats* st = PlayerStats(pLeader);
		return st && (st->isOnLadder || st->isExitingLadder) && st->ladderTop.GetDistance(s_ladder.l.top) < 0.3f;
	}

	// a floor at about z all the way from one place to another (the platform
	// off a ladder's top reaches the leader: not a second tower beside his,
	// the open air between them a ray over it would not see)
	bool FloorBetween(const Vec3& from, const Vec3& to, float z, IPhysicalEntity* pSkip)
	{
		const Vec3 d(to.x - from.x, to.y - from.y, 0.0f);
		const int n = max(1, (int)(d.GetLength() / 0.5f));
		for (int i = 0; i <= n; ++i)
		{
			const Vec3 at = from + d * ((float)i / (float)n);
			ray_hit hit;
			if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, z + 1.0f), Vec3(0, 0, -2.0f), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
				rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, &pSkip, pSkip ? 1 : 0) || fabsf(hit.pt.z - z) > 1.0f)
				return false;
		}
		return true;
	}

	// standing on something of the level's, not the terrain (a platform, a roof)
	bool OnSomething(const Vec3& feet, IPhysicalEntity* pSkip)
	{
		ray_hit hit;
		if (!gEnv->pPhysicalWorld->RayWorldIntersection(feet + Vec3(0, 0, 0.3f), Vec3(0, 0, -1.5f), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
			rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, &pSkip, pSkip ? 1 : 0))
			return false;
		return !hit.bTerrain;
	}

	void LadderGiveUp(const char* why)
	{
		Event("gives up the ladder (its top at %.1f %.1f %.1f): %s", s_ladder.l.top.x, s_ladder.l.top.y, s_ladder.l.top.z, why);
		s_ladder.bad.push_back(std::make_pair(s_ladder.l.top, Now()));
		s_ladder.phase = 0;
	}

	void LadderGrab(CPlayer* pMe)
	{
		// (the sums the grab sends: the server takes it on them by where it
		// stands, not by its look - the look comes there bent by the network)
		pMe->CoopSetLadder(s_ladder.l.top, s_ladder.l.bottom, s_ladder.l.orient);
		pMe->RequestGrabOnLadder(CPlayer::eLAT_Use);
		++s_ladder.tries;
		s_ladder.phase = 2;
		s_ladder.phaseAt = Now();
		Event("takes hold of the ladder to go %s (its top %.1f m over it; try %d)", s_ladder.up ? "up" : "down",
			s_ladder.l.top.z - pMe->GetEntity()->GetWorldPos().z, s_ladder.tries);
	}

	// off the ladder and put at a place (the step off its top that did not
	// get there, a climb that did not move): off it on both games first, or
	// it is pulled back onto the ladder's line
	bool LadderPut(CPlayer* pMe, const Vec3& at, const char* why)
	{
		const SPlayerStats* st = PlayerStats(pMe);
		if (st && (st->isOnLadder || st->isExitingLadder))
		{
			pMe->RequestLeaveLadder(CPlayer::eLAT_ReachedEnd);
			pMe->CoopLeaveLadder();
		}
		if (IPhysicalEntity* pPhys = pMe->GetEntity()->GetPhysics())
		{
			pe_action_set_velocity still;
			still.v.zero();
			pPhys->Action(&still);
		}
		pMe->GetEntity()->SetPos(at + Vec3(0, 0, 0.05f));
		Event("off the ladder: %s, put at %.1f %.1f %.1f", why, at.x, at.y, at.z);
		s_ladder.phase = 0;
		return false;
	}

	bool LadderStep(CPlayer* pMe, const Vec3& pos);

	// off the ladder again: where it went
	bool LadderDone(CPlayer* pMe, const Vec3& pos)
	{
		const SLadder& l = s_ladder.l;
		s_ladder.phase = 0;
		// (a trip that turned back on a stall did not work: not this ladder
		// again at once, or the same stall turns it back again and again)
		if (s_ladder.turned)
			s_ladder.bad.push_back(std::make_pair(l.top, Now()));
		// (off its top short of the floor: the step off is the game's animation,
		// it may not have carried it up there - put on it before it falls. Not
		// when it is somewhere else at once: moved, a load)
		if (s_ladder.up && l.floorZ > -1e8f && pos.z < l.floorZ - 0.5f && pos.z > l.bottom.z + 1.5f && Dist2D(pos, l.top) < 3.0f)
			return LadderPut(pMe, LadderFloorAt(l), string().Format("off its top %.1f m under the floor", l.floorZ - pos.z).c_str());
		// (off its top: the game's step off - an animation - ends moving it back
		// out over the edge at 2-3 m/s, its body not standing on the floor yet:
		// it slid off the watchtower's platform and fell 7 m, the ladder-tower
		// test of 2026-11-03. A moment onto the floor first)
		if (s_ladder.up && l.floorZ > -1e8f && pos.z > l.bottom.z + 1.5f && Dist2D(pos, l.top) < 3.0f)
		{
			s_ladder.phase = 5;
			s_ladder.phaseAt = Now();
			return LadderStep(pMe, pos);
		}
		// (off its foot: a step away from the ladder - he coming down after it
		// stood on its head, the review)
		if (!s_ladder.up && Dist2D(pos, l.bottom) < 1.0f && fabsf(pos.z - l.bottom.z) < 1.5f)
		{
			s_ladder.phase = 5;
			s_ladder.phaseAt = Now();
			return LadderStep(pMe, pos);
		}
		if (s_ladder.up)
			Event("up the ladder (%.1f m)", pos.z - l.bottom.z);
		else
			Event("down the ladder (%.1f m over its foot)", pos.z - l.bottom.z);
		return false;
	}

	// on a ladder, taking hold of one, stepping off its top: true, it has the
	// move this think (nothing else meanwhile: a weapon taken out stops the
	// climb - its animation wants none - the use key or a jump lets go of it)
	bool LadderStep(CPlayer* pMe, const Vec3& pos)
	{
		const SPlayerStats* st = PlayerStats(pMe);
		if (!st)
			return false;
		const bool on = st->isOnLadder, exiting = st->isExitingLadder;
		const float now = Now();
		// (not here a while - down, a cutscene, out of the game: over; still on
		// it - a cutscene held it there: its clocks start again, no stall)
		if (now - s_ladder.seenAt > 1.0f && s_ladder.phase >= 2)
		{
			if (!on && !exiting)
				s_ladder.phase = 0;
			else
			{
				s_ladder.z = pos.z;
				s_ladder.zAt = s_ladder.phaseAt = now;
			}
		}
		s_ladder.seenAt = now;
		// (the follow walked it to the ladder no more: a fight, another order)
		if (s_ladder.phase == 1 && s_ladder.walkFrame < s_walk.frame - 1)
			s_ladder.phase = 0;
		// on one it never meant to take: its use key at a thing by a ladder
		// (OnActionUse grabs the ladder first), a grab the server took late
		if ((on || exiting) && s_ladder.phase < 2)
		{
			s_ladder.l.top = st->ladderTop;
			s_ladder.l.bottom = st->ladderBottom;
			s_ladder.l.orient = st->ladderOrientation;
			s_ladder.l.up = (st->ladderTop - st->ladderBottom).GetNormalizedSafe(Vec3(0, 0, 1));
			s_ladder.l.floorZ = LadderFloor(s_ladder.l);
			// (taken from the floor at its top - GrabOnLadder's rule, over top - 3:
			// back up onto that floor, not 5-8 m down away from its leader)
			s_ladder.up = exiting || (s_ladder.l.floorZ > -1e8f && pos.z > s_ladder.l.top.z - 3.0f);
			s_ladder.turned = false;
			s_ladder.leader = 0;
			s_ladder.phase = exiting ? 4 : 3;
			s_ladder.phaseAt = s_ladder.zAt = now;
			s_ladder.z = pos.z;
			Event("on a ladder it did not mean to take: %s", exiting ? "off at its top" : s_ladder.up ? "back up off it at its top" : "down off it");
		}
		if (s_ladder.phase < 2)
			return false;
		s_ctl.moveDir.zero();
		// onto the floor off its top: its speed out over the edge taken off, a
		// step in; slipping under the floor, put on it
		if (s_ladder.phase == 5)
		{
			const SLadder& l = s_ladder.l;
			if (on || exiting)
			{
				s_ladder.phase = 0;
				return false;
			}
			Vec3 in(-l.orient.x, -l.orient.y, 0.0f);
			in.NormalizeSafe(Vec3(0, -1, 0));
			// (off its foot: a step away from it)
			if (!s_ladder.up)
			{
				const float away = Vec3(pos.x - l.bottom.x, pos.y - l.bottom.y, 0.0f).Dot(-in);
				if (now - s_ladder.phaseAt > 0.8f || away > 1.0f)
				{
					s_ladder.phase = 0;
					Event("down the ladder (%.1f m over its foot)", pos.z - l.bottom.z);
					return false;
				}
				s_ctl.moveDir = -in;
				s_ctl.look = true;
				s_ctl.yaw = Yaw(-in);
				s_ctl.pitch = 0.0f;
				s_ctl.turnRate = 4.0f;
				s_bot.doing = "stepping away from the ladder's foot";
				return true;
			}
			const float inward = Vec3(pos.x - l.top.x, pos.y - l.top.y, 0.0f).Dot(in);
			if (IPhysicalEntity* pPhys = pMe->GetEntity()->GetPhysics())
			{
				pe_status_dynamics dyn;
				if (pPhys->GetStatus(&dyn))
				{
					const float out = -Vec3(dyn.v.x, dyn.v.y, 0.0f).Dot(in);
					if (out > 0.1f)
					{
						pe_action_set_velocity set;
						set.v = dyn.v + in * out;
						pPhys->Action(&set);
					}
				}
			}
			if (pos.z < l.floorZ - 0.4f)
				return LadderPut(pMe, LadderFloorAt(l), "slipping off the floor at its top");
			if (now - s_ladder.phaseAt > 0.8f || inward > 1.4f)
			{
				s_ladder.phase = 0;
				Event("up the ladder (%.1f m)", pos.z - l.bottom.z);
				return false;
			}
			s_ctl.moveDir = in;
			s_ctl.look = true;
			s_ctl.yaw = Yaw(in);
			s_ctl.pitch = 0.0f;
			s_ctl.turnRate = 4.0f;
			s_bot.doing = "stepping onto the floor off the ladder";
			return true;
		}
		if (s_ladder.phase == 2)
		{
			if (on || exiting)
			{
				s_ladder.phase = exiting ? 4 : 3;
				s_ladder.phaseAt = s_ladder.zAt = now;
				s_ladder.z = pos.z;
				Event("on the ladder, %s", s_ladder.up ? "up" : "down");
			}
			// (refused - the server's copy not by it - or lost on the way)
			else if (now - s_ladder.phaseAt > 2.0f)
			{
				if (s_ladder.tries >= 3)
				{
					LadderGiveUp("the server would not let it on (3 tries)");
					return false;
				}
				if (LeaderOnIt(ActorOf(s_ladder.leader)))
				{
					Event("leaves the ladder be: he is on it");
					s_ladder.phase = 0;
					return false;
				}
				LadderGrab(pMe);
			}
			s_bot.doing = "taking hold of the ladder";
			return true;
		}
		if (s_ladder.phase == 3)
		{
			if (exiting)
			{
				s_ladder.phase = 4;
				s_ladder.phaseAt = now;
			}
			else if (!on)
				return LadderDone(pMe, pos);
			else
			{
				// (the left hand's check for the use prompt rewrites the ladder by
				// the look: kept to this one, or the server refuses its way off)
				if (!st->ladderTop.IsEquivalent(s_ladder.l.top, 0.05f) || !st->ladderBottom.IsEquivalent(s_ladder.l.bottom, 0.05f))
					pMe->CoopSetLadder(s_ladder.l.top, s_ladder.l.bottom, s_ladder.l.orient);
				// (he took the ladder too, coming the other way: back after him)
				if (IActor* pHim = LeaderOnIt(ActorOf(s_ladder.leader)) ? ActorOf(s_ladder.leader) : 0)
				{
					const float hisZ = pHim->GetEntity()->GetWorldPos().z;
					if ((s_ladder.up ? hisZ > pos.z : hisZ < pos.z) && fabsf(hisZ - pos.z) < 4.0f)
					{
						s_ladder.up = !s_ladder.up;
						s_ladder.z = pos.z;
						s_ladder.zAt = now;
						Event("%s is on the ladder too, coming %s: back %s", pHim->GetEntity()->GetName(), s_ladder.up ? "up" : "down", s_ladder.up ? "up" : "down");
					}
				}
				s_ctl.ladder = s_ladder.up ? 1 : -1;
				s_ctl.look = true;
				s_ctl.yaw = Yaw(-s_ladder.l.orient);
				s_ctl.pitch = s_ladder.up ? 0.35f : -0.35f;
				s_ctl.turnRate = 3.0f;
				// (no nearer its end 2 s: the step off its top blocked - a railing in
				// the game's ray - or no climb at all; never let go up there)
				if (fabsf(pos.z - s_ladder.z) > 0.15f)
				{
					s_ladder.z = pos.z;
					s_ladder.zAt = now;
				}
				else if (now - s_ladder.zAt > 2.0f)
				{
					const float toTop = s_ladder.l.top.z - pos.z, overFoot = pos.z - s_ladder.l.bottom.z;
					if (s_ladder.up && toTop < 3.0f && s_ladder.l.floorZ > -1e8f)
						return LadderPut(pMe, LadderFloorAt(s_ladder.l), "the step off its top did not come");
					if (!s_ladder.up && overFoot < 2.5f)
					{
						s_ladder.bad.push_back(std::make_pair(s_ladder.l.top, now));
						Event("no further down the ladder, %.1f m over its foot: lets go", overFoot);
						pMe->RequestLeaveLadder(CPlayer::eLAT_None);
						pMe->CoopLeaveLadder();
						s_ladder.phase = 0;
						return false;
					}
					if (!s_ladder.turned)
					{
						s_ladder.turned = true;
						s_ladder.up = !s_ladder.up;
						s_ladder.zAt = now;
						Event("no further %s the ladder (%.1f m over its foot): %s again", s_ladder.up ? "down" : "up", overFoot, s_ladder.up ? "up" : "down");
					}
					else
					{
						s_ladder.bad.push_back(std::make_pair(s_ladder.l.top, now));
						// (no climb either way: at its nearer end)
						if (toTop < overFoot && s_ladder.l.floorZ > -1e8f)
							return LadderPut(pMe, LadderFloorAt(s_ladder.l), "no climb either way");
						const Vec3 foot = s_ladder.l.bottom + s_ladder.l.orient * 0.9f;
						return LadderPut(pMe, Vec3(foot.x, foot.y, GroundUnder(Vec3(foot.x, foot.y, s_ladder.l.bottom.z), s_ladder.l.bottom.z)), "no climb either way");
					}
				}
				s_bot.doing.Format("on the ladder, %s", s_ladder.up ? "up" : "down");
				return true;
			}
		}
		// stepping off its top: the game's animation steps it onto the floor,
		// then it lets go (at most 2.5 s, then put there)
		if (on || exiting)
		{
			if (now - s_ladder.phaseAt > 2.5f)
			{
				if (s_ladder.l.floorZ > -1e8f)
					return LadderPut(pMe, LadderFloorAt(s_ladder.l), "its step off the top took 2.5 s");
				pMe->RequestLeaveLadder(CPlayer::eLAT_ReachedEnd);
				pMe->CoopLeaveLadder();
			}
			s_bot.doing = "stepping off the ladder at its top";
			return true;
		}
		return LadderDone(pMe, pos);
	}

	// following one up a ladder (a watchtower: LeaderUp sees its roof over
	// him, the follow stood under him) or down one (DropToHim drops 3.2 m at
	// most). True: it has the move this think
	bool LadderFollow(CPlayer* pMe, const Vec3& pos, IActor* pLeader, bool threatened)
	{
		static const bool s_off = getenv("COOP_TEST_NO_LADDER") != 0;
		const float now = Now();
		const Vec3 feet = pLeader->GetEntity()->GetWorldPos();
		const char* name = pLeader->GetEntity()->GetName();
		const float rise = feet.z - pos.z;
		if (s_ladder.phase >= 2)
			return true;
		if (s_off || pMe->GetLinkedVehicle() || pLeader->GetLinkedVehicle() || s_carry.mode != eC_None)
		{
			s_ladder.phase = 0;
			return false;
		}
		if (s_ladder.phase == 1)
		{
			// (he is not up there or down there any more, he is on it, a fight on
			// the way up: not now. Down it in a fight too: up there it only stood
			// at the railing, or walked off the edge toward him)
			const bool onIt = LeaderOnIt(pLeader);
			const bool still = !onIt && (s_ladder.up ? rise > 1.5f && Dist2D(feet, s_ladder.l.top) < 10.0f : rise < -1.5f);
			if (!still || (threatened && s_ladder.up))
			{
				Event("leaves the ladder be: %s", onIt ? "he is on it" : still ? "a fight" : s_ladder.up ? "he is not up there now" : "he is not down there now");
				s_ladder.phase = 0;
				return false;
			}
			s_ladder.walkFrame = s_walk.frame;
			const float d = Dist2D(pos, s_ladder.stand);
			if (d < s_ladder.best - 1.0f)
			{
				s_ladder.best = d;
				s_ladder.bestAt = now;
			}
			if (MoveTo(pMe, s_ladder.stand, 0.6f, true, false, ""))
			{
				s_ctl.moveDir.zero();
				LadderGrab(pMe);
				return true;
			}
			if (now - s_ladder.bestAt > 15.0f || now - s_ladder.phaseAt > 60.0f)
			{
				LadderGiveUp(string().Format("no way to it (%.1f m off)", d).c_str());
				return false;
			}
			s_bot.doing.Format("to the ladder %s %s", s_ladder.up ? "up to" : "down after", name);
			return true;
		}
		if ((threatened && rise > 0.0f) || Dist2D(feet, pos) > 30.0f || fabsf(rise) < 2.0f || now < s_ladder.lookAt)
			return false;
		// (he is on a ladder himself: after him once he is off it)
		const SPlayerStats* pHis = PlayerStats(pLeader);
		if (pHis && (pHis->isOnLadder || pHis->isExitingLadder))
			return false;
		s_ladder.lookAt = now + 2.0f;
		IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics();
		const bool up = rise > 0.0f;
		std::vector<SLadder> found;
		SLadder best;
		float bestD = 1e9f;
		if (up)
		{
			// (he stands up on something, not on a hill; the host's way walks up
			// to him: stairs, no ladder)
			IPhysicalEntity* pHisPhys = pLeader->GetEntity()->GetPhysics();
			if (!OnSomething(feet, pHisPhys))
				return false;
			if (now - s_up.wayAt < 12.0f && Dist2D(s_up.wayGoal, feet) < 1.5f && fabsf(s_up.wayEnd.z - feet.z) < 1.0f && Dist2D(s_up.wayEnd, feet) < 3.0f)
				return false;
			LaddersBy(feet, 8.0f, rise + 3.0f, 3.0f, found);
			for (size_t i = 0; i < found.size(); ++i)
			{
				const SLadder& l = found[i];
				const float dd = Dist2D(l.bottom, pos);
				if (LadderBad(l) || Dist2D(l.top, feet) > 8.0f || l.floorZ < -1e8f || fabsf(l.floorZ - feet.z) > 1.0f || l.bottom.z > pos.z + 1.5f || l.bottom.z < pos.z - 4.0f || dd >= bestD
					|| !FloorBetween(LadderFloorAt(l), feet, l.floorZ, pHisPhys))
					continue;
				bestD = dd;
				best = l;
			}
		}
		else
		{
			// (it stands up on something; down a ladder by it to the floor it is on)
			if (!OnSomething(pos, pSelf))
				return false;
			LaddersBy(pos, 8.0f, -rise + 3.0f, 3.0f, found);
			for (size_t i = 0; i < found.size(); ++i)
			{
				const SLadder& l = found[i];
				const float dd = Dist2D(l.top, pos);
				if (LadderBad(l) || dd > 8.0f || l.floorZ < -1e8f || fabsf(l.floorZ - pos.z) > 1.0f || l.bottom.z > pos.z - 2.0f || dd >= bestD
					|| !FloorBetween(pos, LadderFloorAt(l), l.floorZ, pSelf))
					continue;
				bestD = dd;
				best = l;
			}
		}
		if (bestD > 1e8f)
			return false;
		s_ladder.l = best;
		s_ladder.up = up;
		s_ladder.turned = false;
		s_ladder.phase = 1;
		s_ladder.phaseAt = s_ladder.bestAt = now;
		s_ladder.best = 1e9f;
		s_ladder.tries = 0;
		s_ladder.walkFrame = s_walk.frame;
		s_ladder.leader = pLeader->GetEntityId();
		// (up: 0.9 m out from its foot on the climber's side; down: on the floor
		// behind its top)
		s_ladder.stand = up ? Vec3(best.bottom.x, best.bottom.y, pos.z) + best.orient * 0.9f : LadderFloorAt(best);
		Event("goes %s the ladder %s %s (its top %.1f m over it, the floor off it %.1f m)", up ? "up" : "down", up ? "to" : "after", name, best.top.z - pos.z, best.floorZ - pos.z);
		return true;
	}

	// following one up on something: up to him, or a spot below; true: it
	// took the move this think
	bool UpStep(CPlayer* pMe, const Vec3& pos, const Vec3& eye, IActor* pLeader, bool aiming, IActor* pEnemy)
	{
		const float now = Now();
		const Vec3 feet = pLeader->GetEntity()->GetWorldPos();
		const char* name = pLeader->GetEntity()->GetName();
		// a climb up to him under way (not when he jumped down meanwhile)
		if (s_up.climbing)
		{
			if (s_bot.climbUntil > 0.0f && (feet.z - s_bot.climbFromZ < UP_LEAVE || Dist2D(feet, s_up.feet) > 6.0f))
			{
				Event("stops climbing up: %s is not up there any more", name);
				s_bot.climbUntil = 0.0f;
				s_bot.strengthJumpAt = -1.0f;
			}
			if (s_bot.climbUntil > 0.0f)
			{
				ClimbStep(pMe, pos);
				s_bot.doing.Format("climbing up to %s (%.1f m)", name, s_up.rise);
				return true;
			}
			s_up.climbing = false;
			// (still below: that take-off no more once it failed there twice)
			if (pos.z < feet.z - UP_LEAVE)
			{
				if (s_bot.climbFails >= 2)
					UpBadAdd(s_up.takeoff);
				s_up.searchedAt = -100.0f;
			}
		}
		if (DropToHim(pMe, pos, pLeader, aiming))
			return true;
		// (a walk up to him found a moment ago, he still there: the follow)
		if (now < s_up.walkUntil && Dist2D(feet, s_up.feet) < 1.5f)
			return false;
		if (!LeaderUp(pMe, pos, pLeader))
		{
			if (s_up.on)
			{
				s_up.on = false;
				s_up.haveTakeoff = s_up.haveHold = false;
				s_up.told.clear();
				// (the host's way that ended up there: a new one; not on its
				// way to a cover)
				if (!s_bot.haveCover)
				{
					s_bot.path.clear();
					s_bot.pathAt = -100.0f;
				}
				s_bot.local.clear();
				s_bot.stuck = 0;
				s_bot.arriveBlockedSince = -1.0f;
				s_bot.unreachSince = -1.0f;
				s_bot.circleSince = -1.0f;
				s_bot.progSeen = -100.0f;
				if (Dist2D(pos, feet) < 8.0f && UpOnSomething(pMe, pLeader, pos))
					Event("up with %s now", name);
				else
					Event("%s is down again: follows him", name);
			}
			return false;
		}
		if (!s_up.on)
		{
			s_up.on = true;
			s_up.haveTakeoff = s_up.haveHold = false;
			s_up.searchedAt = -100.0f;
			s_up.feet = feet;
		}
		// (he moved up there: look again)
		if (Dist2D(feet, s_up.feet) > 1.5f || fabsf(feet.z - s_up.feet.z) > 1.0f)
		{
			s_up.feet = feet;
			s_up.searchedAt = -100.0f;
			s_up.haveHold = false;
		}
		const bool threatened = now - s_bot.hitAt < 6.0f || s_bot.retreating || (s_bot.enemy && now - s_bot.enemySeenAt < 8.0f);
		if (now - s_up.searchedAt > (s_up.haveTakeoff ? 3.0f : 1.0f))
		{
			s_up.searchedAt = now;
			const float t0 = gEnv->pTimer->GetAsyncCurTime();
			const int way = FindWayUp(pMe, pos, pLeader);
			const float ms = (gEnv->pTimer->GetAsyncCurTime() - t0) * 1000.0f;
			if (way == 2)
			{
				// (the follow walks it: MoveTo's own stalls and ways round as
				// ever, not a fresh start every few seconds)
				s_up.walkUntil = now + 10.0f;
				s_up.on = false;
				s_up.told.clear();
				return false;
			}
			s_up.haveTakeoff = way == 1;
			string said;
			if (s_up.haveTakeoff)
				said.Format("%s is up on %s %.1f m over it: climbs at %.1f %.1f (an edge %.1f m up%s; %.1f ms)", name, s_up.what.c_str(), feet.z - pos.z,
					s_up.takeoff.x, s_up.takeoff.y, s_up.rise, s_up.over ? ", an eave" : "", ms);
			else
				said.Format("%s is up on %s %.1f m over it: no way up for it, waits below (%.1f ms)", name, s_up.what.c_str(), feet.z - pos.z, ms);
			if (threatened)
				said += ", a fight on: stays below";
			// (said once a place)
			if (said.substr(0, said.find('(')) != s_up.told.substr(0, s_up.told.find('(')))
			{
				Event("%s", said.c_str());
				s_up.told = said;
			}
		}
		// (over a fence on the way, landing by the take-off: that climb has the move
		// till it is down; taken for this one's it was "refused here", the place barred
		// for a minute, the review)
		if (s_bot.climbUntil > 0.0f && ClimbStep(pMe, pos))
		{
			s_bot.doing.Format("over what is in the way to %s", name);
			return true;
		}
		// a fight on: no climb now - it keeps its place below, a cover asked
		// for at once (not 4 s in the open first)
		if (threatened || aiming)
		{
			if (aiming && pEnemy && !s_bot.haveCover)
				AskCover(pEnemy, true);
			if (!s_up.haveHold)
			{
				s_up.haveHold = true;
				s_up.hold = pos;
				if (!HeadRoom(pMe, pos, 0.5f))
					FindHold(pMe, pos, pLeader);
			}
			if (!MoveTo(pMe, s_up.hold, 2.5f, false, false, "") && s_bot.stuck >= 2)
				s_up.hold = pos;
			return true;
		}
		if (s_up.haveTakeoff)
		{
			if (Dist2D(pos, s_up.takeoff) > 0.5f)
			{
				s_mayVault = true;
				const bool atTakeoff = MoveTo(pMe, s_up.takeoff, 0.4f, true, false, "");
				s_mayVault = false;
				if (!atTakeoff)
				{
					if (s_bot.stuck >= 2)
					{
						Event("no way to its take-off below %s's edge: another", name);
						UpBadAdd(s_up.takeoff);
						s_up.haveTakeoff = false;
						s_up.searchedAt = -100.0f;
					}
					s_bot.doing.Format("to below the edge, to climb up to %s", name);
					return true;
				}
			}
			s_ctl.moveDir.zero();
			// (the strength jump takes 70 of the energy: it waits for it there)
			CNanoSuit* pSuit = pMe->GetNanoSuit();
			if (!pSuit || pSuit->GetSuitEnergy() < 90.0f)
			{
				LookAt(eye, s_up.edge + Vec3(0, 0, 0.5f), 3.0f);
				s_bot.doing.Format("below the edge: waits for the suit's energy to climb up to %s", name);
				return true;
			}
			string why;
			why.Format("up to %s on %s", name, s_up.what.c_str());
			// (straight up, on over the edge at the top - a wall under the edge
			// too: a run in at it took the head into the roof's structure, up
			// 1.2 m and back, twice a test of the user's canopy; straight up it
			// got on)
			if (StartClimb(pMe, pos, s_up.dir, s_up.rise, why.c_str(), false, s_up.over ? 3.6f : 4.0f, 1, &s_up.takeoff))
			{
				s_up.climbing = true;
				ClimbStep(pMe, pos);
				s_bot.doing.Format("climbing up to %s (%.1f m)", name, s_up.rise);
				return true;
			}
			// (refused here: failed twice lately, no room over its head)
			UpBadAdd(s_up.takeoff);
			s_up.haveTakeoff = false;
			s_up.searchedAt = -100.0f;
		}
		// a spot below in his sight, and there it stands (not for his feet: that
		// was round the hut and to and fro along its wall)
		if (!s_up.haveHold)
			FindHold(pMe, pos, pLeader);
		s_mayVault = true;
		const bool atHold = MoveTo(pMe, s_up.hold, 1.0f, true, false, "");
		s_mayVault = false;
		if (!atHold)
		{
			if (s_bot.stuck >= 2)
			{
				UpBadAdd(s_up.hold);
				s_up.hold = pos;
			}
			s_bot.doing.Format("to a spot below %s (up on %s)", name, s_up.what.c_str());
		}
		else
		{
			const Vec3 f = pLeader->GetEntity()->GetWorldRotation().GetColumn1();
			s_ctl.look = true;
			s_ctl.yaw = Yaw(f);
			s_ctl.pitch = 0.0f;
			s_ctl.turnRate = 2.0f;
			s_bot.doing.Format("below %s (up on %s): waits in his sight", name, s_up.what.c_str());
			// (waiting there: the host's way to his feet now and then - stairs, a
			// ramp it does not see from his feet straight: a walk, LeaderUp)
			static float s_wayAskAt = -100.0f;
			if (now - s_wayAskAt > 6.0f)
			{
				s_wayAskAt = now;
				s_bot.pathAskAt = 0.0f;
				AskPath(feet);
			}
		}
		return true;
	}

	void Think(float frameTime)
	{
		CPlayer* pMe = LocalPlayer();
		// (a LAW shot or a C4 charge not stepped in the last think - Think
		// returned earlier for a revive, a fall back, a ride, a cutscene: over,
		// the LAW put away)
		static int s_thinkFrame = 0;
		++s_thinkFrame;
		if (s_heavy.phase != 0 && s_heavy.steppedFrame != s_thinkFrame - 1 && pMe)
			HeavyLeft(pMe);
		++s_walk.frame;
		s_ctl.moveDir.zero();
		s_ctl.look = false;
		s_ctl.lookAim = false;
		s_ctl.sprint = false;
		s_ctl.jump = false;
		// (a climb MoveTo no longer looks after - there, another order, down: over)
		if (s_bot.climbUntil > 0.0f && Now() - s_bot.climbSeenAt > 0.3f)
		{
			s_bot.climbUntil = 0.0f;
			s_bot.strengthJumpAt = -1.0f;
		}
		s_ctl.crouch = false;
		s_ctl.lean = 0;
		s_ctl.prone = false;
		s_ctl.ladder = 0;
		s_bot.zoomWant = false;
		s_tetherRadius = 0.0f;
		static bool s_wasInGame = false;
		if (!pMe || !InGame(pMe))
		{
			s_wasInGame = false;
			s_heldPhys = 0;
			s_bot.doing = pMe ? "waiting to spawn" : "not in a game";
			return;
		}
		s_heldPhys = HeldPhysics(pMe);
		// (back in the game: joined again after a load, say; what it did
		// before was in another world)
		if (!s_wasInGame)
		{
			s_wasInGame = true;
			s_blownUp.clear();
			s_rocketsIn.clear();
			s_objVehicle.clear();
			s_playerVehicles.clear();
			s_heavyNoLine.clear();
			s_badPlaces.clear();
			// (another level perhaps, its vehicles under the same ids: the host
			// tells the damaged ones again within 10 s)
			s_hostDamage.clear();
			AskVehicleDamage();
			// (the leader's trail, its walk: of the world before)
			s_walk = SWalk();
			// (the ladders: of the world before)
			s_ladder = SLadderGo();
			// (the loot seen and given up: of the world before, its ids taken
			// again by others here - the host's new items after a revive among them)
			s_bot.lootSeen.clear();
			s_bot.lootFailed.clear();
			ResetFight("in the game again");
		}
		if (Now() >= s_bot.statsAt)
		{
			if (s_bot.bursts || s_bot.heldFire || s_bot.stuckTimes || s_bot.unseen || s_bot.turning || s_bot.localPlans)
				CryLogAlways("[CoopAgent] the last minute: %d bursts fired; no shot: %d frames something in the way, %d enemy not in sight, %d turning to him; stuck %d times, %d ways round found close by",
					s_bot.bursts, s_bot.heldFire, s_bot.unseen, s_bot.turning, s_bot.stuckTimes, s_bot.localPlans);
			s_bot.bursts = s_bot.heldFire = s_bot.stuckTimes = s_bot.unseen = s_bot.turning = s_bot.localPlans = 0;
			if (s_bot.fightOpen + s_bot.fightHidden + s_bot.fightPeek + s_bot.fightBack > 1.0f || s_bot.suitSwitches)
				CryLogAlways("[CoopAgent] the last minute in fights: open %.0f s, hidden %.0f s, up from cover %.0f s, falling back %.0f s; %d peeks (shot while up %d, %d leaning out), %d reloads in cover, %d suit switches; %d hits marked; cloaked %.0f s (%d moves), lying down %.0f s",
					s_bot.fightOpen, s_bot.fightHidden, s_bot.fightPeek, s_bot.fightBack, s_bot.peeks, s_bot.peekHits, s_bot.leanPeeks, s_bot.hiddenReloads, s_bot.suitSwitches, s_bot.hitsConfirmed,
					s_bot.cloakSeconds, s_bot.cloaks, s_bot.proneSeconds);
			s_bot.fightOpen = s_bot.fightHidden = s_bot.fightPeek = s_bot.fightBack = s_bot.cloakSeconds = s_bot.proneSeconds = 0.0f;
			s_bot.peeks = s_bot.peekHits = s_bot.leanPeeks = s_bot.hiddenReloads = s_bot.suitSwitches = s_bot.hitsConfirmed = s_bot.cloaks = 0;
			s_bot.statsAt = Now() + 60.0f;
		}
		IViewSystem* pView = g_pGame->GetIGameFramework()->GetIViewSystem();
		const bool down = pMe->GetHealth() <= 0;
		// what happened to it
		if (down != s_bot.wasDown)
		{
			Event(down ? "you are down: a teammate can revive you" : "you are up again");
			s_bot.wasDown = down;
			ResetFight(down ? "down" : "up again");
		}
		if (!down && s_bot.lastHealth > 0 && pMe->GetHealth() < s_bot.lastHealth - 5)
		{
			Event("you were hit: health %d", pMe->GetHealth());
			s_bot.hitAt = Now();
		}
		s_bot.lastHealth = (float)pMe->GetHealth();
		// (a hit the suit's armor took: the energy, not the health, went
		// down; the damage indicator may come late or not at all)
		{
			static float s_lastEnergy = -1.0f;
			CNanoSuit* pSuit = pMe->GetNanoSuit();
			const float energy = pSuit ? pSuit->GetSuitEnergy() : -1.0f;
			if (!down && pSuit && pSuit->GetMode() == NANOMODE_DEFENSE && s_lastEnergy >= 0.0f && energy < s_lastEnergy - 5.0f)
				s_bot.hitAt = Now();
			s_lastEnergy = energy;
		}
		{
			IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
			while (IActor* pActor = it->Next())
			{
				if (!pActor->IsPlayer() || pActor == pMe)
					continue;
				const bool isDown = IsDown(pActor);
				bool& seen = s_bot.downSeen[pActor->GetEntityId()];
				if (isDown != seen)
				{
					Event(isDown ? "%s is down" : "%s is up again", pActor->GetEntity()->GetName());
					if (isDown)
						s_bot.downAt[pActor->GetEntityId()] = Now();
				}
				seen = isDown;
			}
		}
		// something caught in the left hand by the use key (a crate, a bottle
		// next to a weapon it went to pick up): its rifle in one hand, the
		// other at its face; put down again (not thrown: a throw reaches every
		// game now, at whoever stands there). Not what it was told to carry
		if (COffHand* pOffHand = static_cast<COffHand*>(pMe->GetWeaponByClass(CItem::sOffHandClass)))
		{
			const bool ordered = s_carry.prop && pOffHand->CoopHeldId() == s_carry.prop;
			if ((pOffHand->GetOffHandState() & (eOHS_HOLDING_OBJECT | eOHS_HOLDING_NPC)) && !ordered)
			{
				if (s_bot.dropAt <= 0.0f)
					s_bot.dropAt = Now() + 1.0f;
				else if (Now() >= s_bot.dropAt)
				{
					Press(pMe, g_pGame->Actions().zoom, true);
					Press(pMe, g_pGame->Actions().zoom, false);
					s_bot.dropAt = Now() + 1.5f;
					Event("puts down what it caught in the left hand");
				}
			}
			else
				s_bot.dropAt = 0.0f;
		}
		// (a cutscene over: when, for the look below)
		static bool s_inCutscene = false;
		static float s_cutsceneOverAt = -100.0f;
		const bool cutscene = pView && pView->IsPlayingCutScene();
		if (cutscene)
			s_inCutscene = true;
		else if (s_inCutscene)
		{
			s_inCutscene = false;
			s_cutsceneOverAt = Now();
		}
		if (down || cutscene)
		{
			Fire(pMe, false);
			HoldUse(pMe, false, 0);
			s_bot.doing = down ? "down, waiting for a teammate" : "watching a cutscene";
			return;
		}
		// a cutscene puts the host where the story goes on, the companion it
		// leaves where it stood: right after it, far from him or with
		// something between, put next to him (as the cut in single player).
		// The research dome's moved the host 29 m out of the dome; it stayed
		// inside behind a wall (the user's game, 2026-10-22)
		if (Now() - s_cutsceneOverAt > 1.0f && Now() - s_cutsceneOverAt < 6.0f && s_bot.order != eO_Hold && s_bot.order != eO_Goto)
		{
			IActor* pFollow = s_bot.leader.empty() ? HostPlayer() : ActorByName(s_bot.leader.c_str());
			if (!pFollow)
				pFollow = HostPlayer();
			if (pFollow && pFollow->GetHealth() > 0 && !pFollow->GetLinkedVehicle() && !pMe->GetLinkedVehicle())
			{
				const Vec3 me = pMe->GetEntity()->GetWorldPos(), him = pFollow->GetEntity()->GetWorldPos();
				const float apart = Dist2D(me, him);
				if (apart > 25.0f || (apart > 4.0f && !ClearWay(pMe, me, him)))
				{
					Event("the cutscene is over, %s %.0f m off%s: put next to him", pFollow->GetEntity()->GetName(), apart, apart > 25.0f ? "" : " with something between");
					s_bot.askAt = 0.0f;
					Ask(1, pFollow->GetEntity()->GetName());
				}
				s_cutsceneOverAt = -100.0f;
			}
		}
		// the name the host sees
		// (again after joining again: a checkpoint load gives it the default
		// name back)
		static float s_nameAt = 0.0f;
		if (s_pName->GetString()[0] && strcmp(pMe->GetEntity()->GetName(), s_pName->GetString()) && Now() >= s_nameAt)
		{
			s_nameAt = Now() + 5.0f;
			s_bot.named = true;
			string cmd;
			cmd.Format("name %s", s_pName->GetString());
			gEnv->pConsole->ExecuteString(cmd.c_str());
		}

		const Vec3 pos = pMe->GetEntity()->GetWorldPos();
		const Vec3 eye = EyePos(pMe);
		IVehicle* pMyVehicle = pMe->GetLinkedVehicle();
		// (somewhere else at once: a load, the host's game moved it)
		{
			static Vec3 s_thinkPos(ZERO);
			static bool s_thinkPosSet = false;
			static bool s_thinkInVehicle = false;
			// (a car at 30 m/s in a long frame goes 20 m: not then)
			if (s_thinkPosSet && !pMyVehicle && !s_thinkInVehicle && Dist2D(pos, s_thinkPos) > 20.0f)
			{
				string why;
				why.Format("moved %.0f m at once", Dist2D(pos, s_thinkPos));
				ResetFight(why.c_str());
			}
			s_thinkPos = pos;
			s_thinkPosSet = true;
			s_thinkInVehicle = pMyVehicle != 0;
		}

		// pushed under the terrain: a hull coming down on it moves the capsule
		// by up to 2*dt*speed in one physics step, at this game's 16 fps mostly
		// 0.5-2 m, once 2.6 m and 3 m with the hull lying on it (companion-pier-
		// wreck-fall), and with the capsule's centre under the terrain nothing
		// holds it any more: it fell to the sea plane under the pier and drowned
		// there (the user's game of 2026-10-26). Back on the terrain where it
		// stood, at once. Not after a far step (a move; the net's below), not at a
		// place of the level down there (a vis area, a hole in the terrain, a floor
		// right below it); with the hull lying on it only a few times, then the
		// net puts it by the host
		{
			static int s_aboveFrame = -1, s_backs = 0;
			static float s_aboveZ = 0.0f, s_backAt = -100.0f;
			const SStanceInfo* pBody = pMe->GetStanceInfo(pMe->GetStance());
			const float ground = gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y);
			if (pos.z + (pBody ? pBody->heightCollider - pBody->heightPivot : 1.2f) >= ground)
			{
				s_aboveFrame = s_thinkFrame;
				s_aboveZ = pos.z;
			}
			else if (s_aboveFrame == s_thinkFrame - 1 && s_aboveZ - pos.z < 5.0f && !down && !pMyVehicle && !pMe->InZeroG() && !gEnv->p3DEngine->GetVisAreaFromPos(pos))
			{
				if (Now() - s_backAt > 3.0f)
					s_backs = 0;
				IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics();
				ray_hit hit;
				const bool terrainHere = gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(pos.x, pos.y, ground + 0.5f), Vec3(0, 0, -1.0f), ent_terrain,
					rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, &pSelf, pSelf ? 1 : 0) > 0;
				const bool floorBelow = gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 0.5f), Vec3(0, 0, -3.0f), ent_static,
					rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, &pSelf, pSelf ? 1 : 0) > 0;
				if (s_backs < 3 && terrainHere && !floorBelow)
				{
					++s_backs;
					s_backAt = Now();
					Event("pushed under the terrain at %.1f %.1f %.2f, the terrain at %.2f: back on it", pos.x, pos.y, pos.z, ground);
					// (the fall's speed stays through a move)
					if (pSelf)
					{
						pe_action_set_velocity still;
						still.v.zero();
						pSelf->Action(&still);
					}
					pMe->GetEntity()->SetPos(Vec3(pos.x, pos.y, ground + 0.05f));
					return;
				}
			}
		}

		// where it is in its own game, for the host's game: the answer is
		// where the downed teammates lie there (a body falls its own way on
		// each computer), and should the two games have it apart, it is put
		// back where everybody sees it
		if (Now() >= s_bot.reportAt)
		{
			s_bot.reportAt = Now() + 2.0f;
			string where;
			where.Format("%.2f %.2f %.2f %s", pos.x, pos.y, pos.z, pMyVehicle ? pMyVehicle->GetEntity()->GetName() : "-");
			if (CGameRules* pRules = g_pGame->GetGameRules())
				pRules->CoopSendSyncToServer(15, 7, 0, where.c_str(), "", 0, 0.0f);
		}

		// out of the world in its own game: under the terrain over nothing, or
		// swimming in the sea plane under the terrain. Nothing brought it back:
		// both games agreed, so the host's game saw nothing wrong, and the
		// catch-ups count the way on the map (it drowned 14 m under the pier,
		// the host right over it; it fell 260 m to the sea under the tank's
		// tunnel; the user's game of 2026-10-26). A 500 m ray as the fall guard's:
		// a mine's tunnel under the terrain has a floor down there
		{
			static float s_worldAt = 0.0f, s_outSince = -1.0f, s_outAskedAt = -100.0f;
			static Vec3 s_safeAt(ZERO);
			if (pMyVehicle)
				s_outSince = -1.0f;
			else if (Now() >= s_worldAt)
			{
				s_worldAt = Now() + 0.25f;
				const float ground = gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y);
				const bool swimming = pMe->IsSwimming() || pMe->ShouldSwim();
				const char* how = 0;
				// (floating in zero gravity in the alien ship: nothing under it is no fall;
				// in a vis area, Harbor's flooded sewers, the level's tunnels: a place of the
				// level under its terrain, the water there too, the review. Until its breath
				// runs out there: told to hold in a pipe, or under the host on the street,
				// nothing else gets it out, and by the game's code drowning starts after 60 s)
				const SActorStats* pBreath = pMe->GetActorStats();
				const bool levelsOwn = gEnv->p3DEngine->GetVisAreaFromPos(pos) && !(swimming && pBreath && pBreath->headUnderWaterTimer >= 40.0f);
				// (he is down there too, close by: put by him it would only hop round him,
				// past the sewers' last vis area, the review)
				IActor* pHostNow = HostPlayer();
				const Vec3 hostAt = pHostNow ? pHostNow->GetEntity()->GetWorldPos() : Vec3(ZERO);
				const bool withHost = pHostNow && pHostNow != pMe && hostAt.GetDistance(pos) < 30.0f
					&& hostAt.z < gEnv->p3DEngine->GetTerrainElevation(hostAt.x, hostAt.y) - 1.0f;
				if (pos.z < ground - 1.0f && !pMe->InZeroG() && !levelsOwn && !withHost)
				{
					IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics();
					ray_hit floor;
					if (swimming)
						how = "in the water under the terrain";
					else if (!gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 0.5f), Vec3(0, 0, -500.0f), ent_static | ent_terrain,
						rwi_stop_at_pierceable | rwi_colltype_any, &floor, 1, &pSelf, pSelf ? 1 : 0))
						how = "over nothing under the terrain";
				}
				const SActorStats* pWorldStats = pMe->GetActorStats();
				if (!how && !swimming && pWorldStats && pWorldStats->inAir <= 0.05f)
					s_safeAt = pos;
				if (!how)
					s_outSince = -1.0f;
				else if (s_outSince < 0.0f)
					s_outSince = Now();
				else if (Now() - s_outSince >= 0.5f && Now() - s_outAskedAt > 2.0f)
				{
					s_outAskedAt = Now();
					Event("out of the world (%s) at %.1f %.1f %.1f, the terrain at %.1f: back up", how, pos.x, pos.y, pos.z, ground);
					// (the fall's speed stays through a move)
					if (IPhysicalEntity* pPhys = pMe->GetEntity()->GetPhysics())
					{
						pe_action_set_velocity still;
						still.v.zero();
						pPhys->Action(&still);
					}
					s_bot.askAt = 0.0f;
					Ask(9, string().Format("%.2f %.2f %.2f", s_safeAt.x, s_safeAt.y, s_safeAt.z).c_str());
				}
			}
		}

		// a ladder: nothing else while on one or taking hold of it
		if (LadderStep(pMe, pos))
		{
			Fire(pMe, false);
			HoldUse(pMe, false, 0);
			return;
		}

		// a grenade throw begun is finished first (a second or two)
		if (s_gren.phase != 0)
		{
			if (pMyVehicle || pMe->GetHealth() <= 0)
			{
				if (s_gren.phase == 2)
					Press(pMe, g_pGame->Actions().grenade, false);
				s_gren.phase = 0;
			}
			else if (GrenadeStep(pMe, pos, eye, ActorOf(s_bot.enemy)))
				return;
		}

		// the one it follows
		IActor* pLeader = s_bot.leader.empty() ? HostPlayer() : ActorByName(s_bot.leader.c_str());
		if (!pLeader)
			pLeader = HostPlayer();
		TrailStep(pLeader);
		LadderWatch(pMe, pLeader);
		// the suit's mode on every way out of here (falling back, reviving,
		// picking up, getting into a vehicle return early: the cloak to get
		// away never came, a speed or strength mode stayed on with no armor)
		struct SSuitAtEnd
		{
			CPlayer* pMe;
			Vec3 pos;
			IActor* pLeader;
			~SSuitAtEnd()
			{
				FaceStep(pMe);
				ZoomStep(pMe);
				SuitStep(pMe, pos, pLeader, ActorOf(s_bot.enemy));
			}
		} suitAtEnd = { pMe, pos, pLeader };

		// an order with a thing: to it, aimed, the key (a teammate down, shot
		// at a moment ago: that first)
		if (!pMyVehicle && s_carry.mode != eC_None)
		{
			const bool busy = Now() - s_bot.hitAt < 3.0f
				|| (s_bot.order != eO_Hold && s_bot.order != eO_Goto && DownedTeammate(pMe, pos, 2000.0f));
			if (CarryStep(pMe, pos, eye, busy))
				return;
		}

		// ---- reviving comes first (unless ordered to stay), however far: the
		// host down 200 m off (it had been put back where it got into a car)
		// and only 80 m looked at, it stood there (2026-10-15)
		IActor* pDowned = (s_bot.order == eO_Hold || s_bot.order == eO_Goto) ? 0 : DownedTeammate(pMe, pos, 2000.0f);
		if (pDowned && !pMyVehicle)
		{
			// it makes its way there (around walls and rocks, by the host's
			// navigation), shooting back at whoever shoots at it; at the body
			// an enemy close by is dealt with first (it would kill both). The
			// body where the host's game has it: there the revive counts (in
			// its own game the body may have fallen elsewhere, over a fence)
			Vec3 body = pDowned->GetEntity()->GetWorldPos();
			Vec3 hostBody;
			if (CoopAgent::HostBodyPos(pDowned->GetEntityId(), hostBody))
			{
				if (Dist2D(hostBody, body) > 1.0f && s_bot.bodyToldFor != pDowned->GetEntityId())
				{
					s_bot.bodyToldFor = pDowned->GetEntityId();
					Event("%s lies at %.1f %.1f %.1f in the host's game, %.1f m from where its own game has him: goes by the host's",
						pDowned->GetEntity()->GetName(), hostBody.x, hostBody.y, hostBody.z, Dist2D(hostBody, body));
				}
				body = hostBody;
			}
			const float d = Dist2D(body, pos);
			if (s_bot.downedFor != pDowned->GetEntityId())
			{
				s_bot.downedFor = pDowned->GetEntityId();
				s_bot.downedSince = Now();
				// (the tether: 12 m round him, or as far as it is now - set once,
				// not following it about: a cover asked for was dropped again
				// with each step, the review)
				s_bot.tetherRadiusFor = max(12.0f, d + 2.0f);
			}
			ChooseWeapon(pMe, false);
			// (hit a moment ago: whoever it can see within 80 m, so it shoots
			// back at a rifleman 25 m off instead of keeping down at the body
			// while he hits it, the review, 2026-10-16)
			const bool hitLately = Now() - s_bot.hitAt < 3.0f;
			EntityId enemy = s_bot.fireAtWill ? PickEnemy(pMe, eye, hitLately ? 80.0f : d > 3.0f ? 60.0f : 18.0f, 0.0f) : 0;
			IActor* pEnemy = ActorOf(enemy);
			if (enemy != s_bot.enemy)
			{
				if (enemy && enemy != s_bot.lastFought)
					Event("fighting %s on the way to %s", NameOf(enemy), pDowned->GetEntity()->GetName());
				if (enemy)
					s_bot.lastFought = enemy;
				s_bot.enemy = enemy;
			}
			// at the body: close, about level with it and nothing solid
			// between (behind a fence it goes round, it does not press the
			// use key through it). Close for long and still something
			// between (he lies half in a rock): from there then. A revive
			// under way goes on a step further off and with an enemy not
			// close (not by a vehicle about to blow, below)
			const bool reach = d <= 1.6f && CanReach(pMe, pos, pDowned, body);
			if (d <= 1.6f && !reach)
			{
				if (s_bot.reachFailSince < 0)
				{
					s_bot.reachFailSince = Now();
					Event("next to %s, but something is in the way: around it", pDowned->GetEntity()->GetName());
				}
			}
			else
				s_bot.reachFailSince = -1;
			const bool reviving = s_bot.useHeld && s_bot.useFor == pDowned->GetEntityId() && CoopRevive::IsBeingRevived(pDowned->GetEntityId());
			const bool enemyClose = pEnemy && Dist2D(pEnemy->GetEntity()->GetWorldPos(), pos) < 10.0f;
			// under fire: hit a moment ago (it cannot tell a miss)
			const bool underFire = Now() - s_bot.hitAt < 3.0f;
			const bool atBody = reach || (d <= 1.6f && s_bot.reachFailSince >= 0 && Now() - s_bot.reachFailSince > 8.0f) || (reviving && d <= 2.6f);
			// (the use key stays held under its cloak at the body with nobody
			// within 6 m: let go every frame, the revive never ended, the review)
			const bool foeVeryClose = pEnemy && Dist2D(pEnemy->GetEntity()->GetWorldPos(), pos) < 6.0f;
			if (pEnemy && !(reviving && atBody && !enemyClose) && !(s_bot.cloakEscape && s_bot.cloakForRevive && atBody && !foeVeryClose))
				HoldUse(pMe, false, 0);
			// held to him: no cover, no fall back farther from him than 12 m
			// (or than it is now: one not farther from him is fine)
			s_tether = body;
			s_tetherRadius = s_bot.tetherRadiusFor;
			// (a cover from before far from him: none, the next ask is held to
			// him; it fought from 30 m off, the user's game)
			if (s_bot.haveCover && Dist2D(s_bot.cover, body) > s_tetherRadius + 2.0f)
			{
				s_bot.haveCover = false;
				s_bot.coverAskAt = Now() + 1.0f;
			}
			// (one within 6 m sees through its cloak: the cloak ends, it fights
			// him; else it crouched cloaked at the body, neither shooting nor
			// reviving, the review)
			if (foeVeryClose && s_bot.cloakEscape && s_bot.cloakForRevive)
			{
				s_bot.cloakEscape = false;
				CryLogAlways("[CoopAgent] the cloaked move is over (%s %.0f m off: shoots him)", pEnemy->GetEntity()->GetName(), Dist2D(pEnemy->GetEntity()->GetWorldPos(), pos));
			}
			// (a cloak of the fight going on: over, the revive decides; it sat
			// cloaked at the body neither shooting nor reviving, the review)
			if (s_bot.cloakEscape && !s_bot.cloakForRevive && !s_bot.retreating)
			{
				s_bot.cloakEscape = false;
				CryLogAlways("[CoopAgent] the cloaked move is over (%s is down: to him)", pDowned->GetEntity()->GetName());
			}
			// badly hurt: out of the fire first (dead it revives nobody)
			if (Survive(pMe, pos, eye, pEnemy))
				return;
			// (it up a watchtower, he down below it, or the other way round: by
			// its ladder; its squares never step down more than half a metre, the
			// put-next waits 30 s and wants him over 6 m off, the review. The
			// trigger let go: a burst of the last think stayed held all the way)
			if (LadderFollow(pMe, pos, pDowned, false))
			{
				Fire(pMe, false);
				HoldUse(pMe, false, 0);
				s_bot.reviveSince = -1;
				s_bot.reachFailSince = -1;
				return;
			}
			// (a vehicle shot almost to pieces next to him, see below)
			IVehicle* pBomb = 0;
			{
				IVehicleIteratorPtr pVs = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
				while (IVehicle* pV = pVs->Next())
					if (!Wrecked(pV) && DamageOf(pV) > 0.9f && Dist2D(pV->GetEntity()->GetWorldPos(), body) < 7.0f)
					{
						pBomb = pV;
						break;
					}
			}
			// (a revive under way too: the camp's jeep blew up by the host's
			// body while the companion revived him, 108 damage; the review.
			// Not for ever: 40 s after it came there it goes to him anyway)
			// (the 40 s from when it is within 15 m of him or of it with the
			// danger on, not from when he went down or it was found: it came
			// late and waited for nothing; and each downing its own - by the
			// same car the next time it waited not at all, the review)
			// (afresh for a downing after its 40 s began, as its game saw him go
			// down - not for which of two down by it it goes to now: each switch
			// gave it a fresh 40 s; and seen while it was down itself too, the
			// review)
			static EntityId s_bombId = 0;
			static float s_bombSince = -1.0f;
			std::map<EntityId, float>::const_iterator downAt = s_bot.downAt.find(pDowned->GetEntityId());
			const float downing = downAt != s_bot.downAt.end() ? downAt->second : s_bot.downedSince;
			const bool bombDanger = underFire || pEnemy || Now() - s_bot.hitAt < 8.0f;
			if (!pBomb)
				s_bombId = 0;
			else if (pBomb->GetEntityId() != s_bombId || (s_bombSince >= 0.0f && downing > s_bombSince))
			{
				s_bombId = pBomb->GetEntityId();
				s_bombSince = -1.0f;
			}
			if (pBomb && s_bombSince < 0.0f && bombDanger && (d < 15.0f || Dist2D(pos, pBomb->GetEntity()->GetWorldPos()) < 15.0f))
				s_bombSince = Now();
			const bool bombWait = pBomb && s_bombSince >= 0.0f && Now() - s_bombSince < 40.0f && bombDanger;
			// in danger on the way: to him cloaked when the energy is enough
			// for the way (5 a metre) and a little more (holding the use key
			// does not end the cloak); it lay "down until it stops" at energy
			// 200 before, or fought its way there in the open
			if (!bombWait)
			{
				CNanoSuit* pReviveSuit = pMe->GetNanoSuit();
				const float reviveEnergy = pReviveSuit ? pReviveSuit->GetSuitEnergy() : 0.0f;
				const bool danger = underFire || pEnemy || Now() - s_bot.hitAt < 8.0f;
				// (one within 6 m sees through the cloak: fought first. At the
				// body hit with energy 200, a soldier 8 m off, it did not cloak:
				// two more hits and the energy was gone, then it was killed)
				const bool enemyVeryClose = pEnemy && Dist2D(pEnemy->GetEntity()->GetWorldPos(), pos) < 6.0f;
				if (danger && !s_bot.cloakEscape && !enemyVeryClose && d < 40.0f && CanCloak(pMe)
					&& (atBody ? underFire && reviveEnergy >= 40.0f : d > 3.0f && reviveEnergy >= CloakNeed(d) + 5.0f))
				{
					string why;
					why.Format("%s %s %.0f m off, %s", atBody ? "to revive" : "to", pDowned->GetEntity()->GetName(), d, underFire ? "under fire" : "enemies about");
					StartCloakedMove(pMe, body, why.c_str(), reviveEnergy);
					s_bot.cloakForRevive = true;
				}
			}
			// a vehicle shot almost to pieces next to him: one more hit and it
			// blows. Not into that while they shoot: the camp's jeep at 0.996
			// blew up by the host's body and took the companion with it (the
			// autotester's companion-crossfire-camp). It waits 10 m off, fights
			{
				if (bombWait)
				{
					const Vec3 bombAt = pBomb->GetEntity()->GetWorldPos();
					static EntityId s_bombTold = 0;
					if (s_bombTold != pBomb->GetEntityId())
					{
						s_bombTold = pBomb->GetEntityId();
						Event("%s lies by %s, shot almost to pieces: keeps away from it while they shoot", pDowned->GetEntity()->GetName(), pBomb->GetEntity()->GetName());
					}
					if (s_bot.cloakEscape && s_bot.cloakForRevive)
						s_bot.cloakEscape = false;
					s_bot.reviveSince = -1;
					HoldUse(pMe, false, 0);
					// (a cover held to him, away from it, rather than the open: it
					// waited in their sight, the review. One by it - given while
					// the car was still whole - is none: it held one by the jeep,
					// unused, and asked for no other; 7.5 m: the host's are 8 m off
					// it, rounded)
					if (s_bot.haveCover && Dist2D(s_bot.cover, bombAt) < 7.5f)
					{
						Event("its cover is %.1f m from %s, shot almost to pieces: another one", Dist2D(s_bot.cover, bombAt), pBomb->GetEntity()->GetName());
						s_bot.haveCover = false;
					}
					if (pEnemy && !s_bot.haveCover)
						AskCover(pEnemy);
					if (pEnemy && s_bot.haveCover && FightFromCover(pMe, pos, pEnemy))
					{
						FightStep(pMe, eye, pEnemy);
						s_bot.doing.Format("in cover away from %s by %s", pBomb->GetEntity()->GetName(), pDowned->GetEntity()->GetName());
						return;
					}
					// (away from it, not off its tether to him)
					if (Dist2D(pos, bombAt) < 10.0f && (Dist2D(pos, bombAt) < 6.0f || s_tetherRadius <= 0.0f || Dist2D(pos, s_tether) < s_tetherRadius - 1.0f))
					{
						Vec3 away = pos - bombAt;
						away.z = 0;
						s_ctl.moveDir = Steer(pMe, pos, away.GetNormalizedSafe(Vec3(0, 1, 0)));
					}
					else
						s_ctl.crouch = true;
					if (pEnemy)
						FightStep(pMe, eye, pEnemy);
					else
						Fire(pMe, false);
					s_bot.doing.Format("waiting 10 m from %s by %s", pBomb->GetEntity()->GetName(), pDowned->GetEntity()->GetName());
					return;
				}
			}
			// (cloaked, or the cloak asked for a moment ago: the suit takes it a
			// frame later)
			const bool cloakedWay = s_bot.cloakEscape && s_bot.cloakForRevive
				&& ((pMe->GetNanoSuit() && pMe->GetNanoSuit()->GetMode() == NANOMODE_CLOAK) || Now() - s_bot.cloakSince < 1.5f);
			if (!atBody && pEnemy && d > 4.0f && Dist2D(pEnemy->GetEntity()->GetWorldPos(), pos) < 40.0f
				&& Now() - s_bot.downedSince < 40.0f && !cloakedWay)
			{
				// an enemy close: the way is cleared first (from here or from
				// cover close by), not walked into
				s_bot.reviveSince = -1;
				FightStep(pMe, eye, pEnemy);
				if (Now() - s_bot.hitAt < 3.0f && !s_bot.haveCover)
					AskCover(pEnemy);
				if (!FightFromCover(pMe, pos, pEnemy))
					Dodge(pos, pEnemy);
				s_bot.doing.Format("clearing the way to %s (%.0f m): fighting %s", pDowned->GetEntity()->GetName(), d, pEnemy->GetEntity()->GetName());
			}
			else if (!atBody && !pEnemy && underFire && !cloakedWay)
			{
				// shot at by someone it cannot shoot back at: running to the body
				// now would get it killed too; down, until the shots stop
				s_bot.reviveSince = -1;
				s_ctl.moveDir.zero();
				s_ctl.crouch = true;
				Fire(pMe, false);
				s_bot.doing.Format("under fire on the way to %s (%.0f m): down until it stops", pDowned->GetEntity()->GetName(), d);
			}
			else if (!atBody)
			{
				s_mayVault = true;
				MoveTo(pMe, body, 0.9f, !pEnemy && !cloakedWay, false, pDowned->GetEntity()->GetName());
				s_mayVault = false;
				s_bot.reviveSince = -1;
				// no nearer to him for long - no way its body walks there: up the rise by
				// Tank's AA gun it climbed and slid back for a minute, the host lying up
				// there till the user quit, 2026-11-02 - put next to him, as the host's
				// game puts it by one it could not revive for long
				if (!OldMove())
				{
					const float now = Now();
					if (s_walk.reviveFor != pDowned->GetEntity()->GetName() || now - s_walk.reviveSeen > 2.0f || d < s_walk.reviveBest - 3.0f)
					{
						s_walk.reviveFor = pDowned->GetEntity()->GetName();
						s_walk.reviveBest = d;
						s_walk.reviveBestAt = now;
					}
					s_walk.reviveSeen = now;
					if (now - s_walk.reviveBestAt > 30.0f && d > 6.0f)
					{
						Event("no nearer to %s lying %.0f m off for %.0f s (no way for its body there): put next to him", pDowned->GetEntity()->GetName(), d, now - s_walk.reviveBestAt);
						Ask(4, pDowned->GetEntity()->GetName());
						s_walk.reviveBestAt = now;
					}
				}
				// (the climb has the view while it climbs: over a fence it faces across
				// it, and it jumps only so; looking at the body it stood there, the review)
				const bool climbing = s_bot.climbUntil > 0.0f;
				if (cloakedWay)
				{
					Fire(pMe, false);
					HoldUse(pMe, false, 0);
					// (at the body only close by or in a straight walk: the way there went
					// north first with him south, it walked it backwards, 2026-11-02)
					if (!climbing && (d < 8.0f || s_bot.toClear || OldMove()))
						LookAt(eye, body + Vec3(0, 0, 1.2f), 6.0f);
					s_bot.doing.Format("to %s cloaked (%.0f m)", pDowned->GetEntity()->GetName(), d);
				}
				else if (pEnemy)
				{
					if (!climbing)
						FightStep(pMe, eye, pEnemy);
					s_bot.doing.Format("making its way to %s (%.0f m), fighting %s", pDowned->GetEntity()->GetName(), d, pEnemy->GetEntity()->GetName());
				}
				else
				{
					Fire(pMe, false);
					HoldUse(pMe, false, 0);
					if (!climbing && (d < 8.0f || s_bot.toClear || OldMove()))
						LookAt(eye, body + Vec3(0, 0, 1.2f), 6.0f);
					s_bot.doing.Format("running to revive %s (%.0f m)", pDowned->GetEntity()->GetName(), d);
				}
			}
			else if (pEnemy && !(reviving && !enemyClose) && !(cloakedWay && !foeVeryClose))
			{
				s_ctl.moveDir.zero();
				s_ctl.crouch = true;
				FightStep(pMe, eye, pEnemy);
				s_bot.doing.Format("at %s, fighting %s first", pDowned->GetEntity()->GetName(), pEnemy->GetEntity()->GetName());
			}
			else if (underFire && !cloakedWay)
			{
				// shot at and nobody it can shoot back at (or they are out of its
				// line of fire): no revive under fire (cloaked it revives) (a revive under way stops
				// too), down by the body until the shots stop. Not shot at: it
				// revives, enemies about or not (those it cannot hit and who do
				// not shoot at it are no reason to wait)
				HoldUse(pMe, false, 0);
				s_ctl.moveDir.zero();
				s_ctl.crouch = true;
				Fire(pMe, false);
				s_bot.reviveSince = -1;
				s_bot.doing.Format("at %s, under fire: down until it stops", pDowned->GetEntity()->GetName());
			}
			else
			{
				Fire(pMe, false);
				LookAt(eye, body, 6.0f);
				if (s_bot.reviveSince < 0)
					s_bot.reviveSince = Now();
				// the use key goes to the nearest downed teammate within reach
				if (!s_bot.useHeld || s_bot.useFor != pDowned->GetEntityId())
				{
					HoldUse(pMe, false, 0);
					HoldUse(pMe, true, pDowned->GetEntityId());
				}
				else if (Now() - s_bot.useSince > 4.0f && !CoopRevive::IsBeingRevived(pDowned->GetEntityId()))
				{
					// the host's game has it a little elsewhere (something in
					// the way there, not here): a step closer, then again
					HoldUse(pMe, false, 0);
					s_ctl.moveDir = Vec3(body.x - pos.x, body.y - pos.y, 0).GetNormalizedSafe(Vec3(0, 1, 0));
					// still not: a fresh way to the body (never put there: it walks)
					if (Now() - s_bot.reviveSince > 12.0f)
					{
						s_bot.pathAt = -100.0f;
						AskPath(body);
						s_bot.reviveSince = Now();
					}
				}
				else if (Now() - s_bot.useSince > 6.0f)
					HoldUse(pMe, false, 0);    // pressed again next frame
				s_bot.doing.Format("reviving %s", pDowned->GetEntity()->GetName());
			}
			return;
		}
		s_bot.reviveSince = -1;
		s_bot.reachFailSince = -1;
		s_bot.bodyToldFor = 0;
		s_bot.downedFor = 0;
		HoldUse(pMe, false, 0);
		if (s_bot.cloakEscape && s_bot.cloakForRevive)
		{
			s_bot.cloakEscape = false;
			CryLogAlways("[CoopAgent] the cloaked move is over (nobody down to revive any more)");
		}
		s_bot.cloakForRevive = false;
		if (s_bot.order == eO_Revive)
			s_bot.order = eO_Free;

		// ---- vehicles: along with the one it follows
		const bool follows = s_bot.order == eO_Free || s_bot.order == eO_Follow;
		// (what it makes of its vehicle, once a second while it is in one)
		static float s_vehTraceAt = 0.0f;
		static string s_vehTraceLast;
		IVehicleSeat* pTraceSeat = pMyVehicle ? pMyVehicle->GetSeatForPassenger(pMe->GetEntityId()) : 0;
		IVehicle* pTraceLeaderVehicle = pMyVehicle && pLeader ? pLeader->GetLinkedVehicle() : 0;
		// its vehicle is updated every frame while it rides. A client updates a
		// vehicle (its seats, the gun, the turret, the engine) only while it
		// counts as seen or near, and the companion renders nothing; the seat
		// it sat down in stays "entering" until the seat's update ends it, and
		// till then the vehicle hands it no gun: never one shot from the car's
		// gun in the user's games of 2026-10-16/17 ("seat state 1", "gun (0.00
		// 0.00 0.00)", powered=0; there the car was hidden in its game, see
		// below). Forced as the game's own items do (CItem::RequireUpdate)
		bool forced = false;
		// one its own game keeps hidden by itself (the server shows every
		// vehicle to a joining player; this is in case one is still missed):
		// the engine updates no hidden entity, whatever is forced. Not one the
		// server hid (the story disabled the vehicle it sits in: as for
		// everybody), and the 2 s are its vehicle's
		static float s_hiddenSince = -1.0f;
		static EntityId s_hiddenVehicle = 0;
		if (!pMyVehicle || pMyVehicle->GetEntityId() != s_hiddenVehicle)
		{
			s_hiddenVehicle = pMyVehicle ? pMyVehicle->GetEntityId() : 0;
			s_hiddenSince = -1.0f;
		}
		if (pMyVehicle && !gEnv->bServer && pMyVehicle->GetGameObject())
		{
			if (!pMyVehicle->GetEntity()->IsHidden() || CoopAI::ServerSaysHidden(pMyVehicle->GetEntityId()))
				s_hiddenSince = -1.0f;
			else if (s_hiddenSince < 0.0f)
				s_hiddenSince = Now();
			else if (Now() - s_hiddenSince > 2.0f)
			{
				pMyVehicle->GetEntity()->Hide(false);
				Event("%s was hidden in its own game for 2 s while it rode in it: shown", pMyVehicle->GetEntity()->GetName());
				s_hiddenSince = -1.0f;
			}
			static ICVar* pForce = gEnv->pConsole->GetCVar("coop_test_vehicle_force");
			if (!pForce || pForce->GetIVal())
			{
				IGameObject* pGO = pMyVehicle->GetGameObject();
				pGO->ForceUpdateExtension(pMyVehicle, IVehicle::eVUS_Always);
				pGO->ForceUpdateExtension(pMyVehicle, IVehicle::eVUS_EnginePowered);
				pGO->ForceUpdateExtension(pMyVehicle, IVehicle::eVUS_PassengerIn);
				forced = true;
			}
		}
		// (its seat's transition here, each change: one that stayed "entering"
		// left it without the gun for the whole ride, the user's game of
		// 2026-10-17)
		{
			static int s_seatState = -1;
			static float s_seatStateSince = 0.0f;
			const int seatState = pTraceSeat ? (int)pTraceSeat->GetCurrentTransition() : -1;
			if (seatState != s_seatState)
			{
				if (pTraceSeat)
				{
					CryLogAlways("[CoopAgent] its seat %s of %s: transition %d -> %d (%.1f s after the last change), gun %s; the vehicle %s, %s",
						pTraceSeat->GetSeatName(), pMyVehicle->GetEntity()->GetName(), s_seatState, seatState, Now() - s_seatStateSince,
						pMyVehicle->GetCurrentWeaponId(pMe->GetEntityId()) ? "in hand" : "none", forced ? "updated every frame" : "left to the engine",
						VehicleUpdateInfo(pMyVehicle).c_str());
				}
				else
					CryLogAlways("[CoopAgent] its seat: none any more (transition was %d for %.1f s)", s_seatState, Now() - s_seatStateSince);
				s_seatState = seatState;
				s_seatStateSince = Now();
			}
		}
		string vehTrace;
		if (pMyVehicle)
			vehTrace.Format("%s|%s|%d|%d|%s", pMyVehicle->GetEntity()->GetName(), pTraceSeat ? pTraceSeat->GetSeatName() : "-", (int)s_bot.fireAtWill,
				(int)s_bot.order, pTraceLeaderVehicle ? pTraceLeaderVehicle->GetEntity()->GetName() : "-");
		if (pMyVehicle && (Now() >= s_vehTraceAt || vehTrace != s_vehTraceLast))
		{
			// (every 5 s while its seat is still "entering": the judge's D22)
			s_vehTraceAt = Now() + (pTraceSeat && pTraceSeat->GetCurrentTransition() == IVehicleSeat::eVT_Entering ? 5.0f : 30.0f);
			s_vehTraceLast = vehTrace;
			IVehicleSeat* pSeat = pTraceSeat;
			IVehicle* pLeaderVehicle = pTraceLeaderVehicle;
			CryLogAlways("[CoopAgent] in %s: seat %s (gunner %d, driver %d, transition %d, gun %d), fire at will %d, order %d, the leader %s in %s; %s",
				pMyVehicle->GetEntity()->GetName(), pSeat ? pSeat->GetSeatName() : "-", pSeat ? (int)pSeat->IsGunner() : -1,
				pSeat ? (int)pSeat->IsDriver() : -1, pSeat ? (int)pSeat->GetCurrentTransition() : -1,
				pMyVehicle->GetCurrentWeaponId(pMe->GetEntityId()) ? 1 : 0, (int)s_bot.fireAtWill, (int)s_bot.order,
				pLeader ? pLeader->GetEntity()->GetName() : "-", pLeaderVehicle ? pLeaderVehicle->GetEntity()->GetName() : "nothing",
				VehicleUpdateInfo(pMyVehicle).c_str());
		}
		if (follows && pLeader)
		{
			IVehicle* pLeaderVehicle = pLeader->GetLinkedVehicle();
			if (pLeaderVehicle && pLeaderVehicle->IsDestroyed())
				pLeaderVehicle = 0;    // (a wreck: nothing to get into)
			if (pLeaderVehicle && pMyVehicle != pLeaderVehicle)
			{
				if (pMyVehicle)
					Ask(2, "");
				else
				{
					// it walks (runs) to the vehicle and gets in next to it; put
					// in only when the vehicle is far off (it drove away)
					const Vec3 at = pLeaderVehicle->GetEntity()->GetWorldPos();
					const float d = Dist2D(at, pos);
					// (its gun is the companion's seat: from anywhere - a VTOL is
					// not there to walk to)
					const bool crewed = CrewSeatFor(pLeaderVehicle);
					if (d < 5.0f || d > 80.0f || crewed)
					{
						Ask(3, pLeaderVehicle->GetEntity()->GetName());
						s_bot.doing.Format("getting into %s's vehicle", pLeader->GetEntity()->GetName());
						// (no climb onto it, armor: SuitStep, the follow case)
						if (d < 5.0f || crewed)
						{
							s_boardingAt = Now();
							s_bot.climbUntil = 0.0f;
							s_bot.strengthJumpAt = -1.0f;
						}
					}
					else
					{
						MoveTo(pMe, at, 4.0f, true, false, "");
						s_bot.doing.Format("going to %s's vehicle (%.0f m)", pLeader->GetEntity()->GetName(), d);
						return;
					}
				}
			}
			else if (pMyVehicle && pMyVehicle == pLeaderVehicle && CrewOf(pMyVehicle))
			{
				// (in his vehicle, not at its gun: to the gun)
				IVehicleSeat* pSeatNow = pMyVehicle->GetSeatForPassenger(pMe->GetEntityId());
				if (pSeatNow && !(pSeatNow->IsGunner() && !pSeatNow->IsDriver()))
					Ask(3, pMyVehicle->GetEntity()->GetName());
			}
			else if (pMyVehicle && !pLeaderVehicle)
			{
				// (at the gun of his own vehicle, as the story's soldier stays
				// there when he gets out: while he is near and nobody is down)
				IVehicleSeat* pSeatNow = pMyVehicle->GetSeatForPassenger(pMe->GetEntityId());
				const bool stays = CrewOf(pMyVehicle) && pSeatNow && pSeatNow->IsGunner() && !pSeatNow->IsDriver() && pLeader->GetHealth() > 0
					&& pLeader->GetEntity()->GetWorldPos().GetDistance(pos) < 40.0f && !DownedTeammate(pMe, pos, 2000.0f);
				if (!stays)
				{
					Ask(2, "");
					s_bot.doing = "getting out of the vehicle";
				}
			}
		}
		if (pMyVehicle && pMyVehicle->IsDestroyed())
		{
			// a wreck: no seat action works any more (CryAction drops them),
			// its gun neither turns nor fires; it sat in one for good,
			// "turning" to its enemy (the autotester's game, 2026-10-16)
			VehicleFire(pMe, pMyVehicle, false);
			Ask(2, "");
			if (s_bot.doing.find("wreck") == string::npos)
				Event("%s is destroyed: gets out", pMyVehicle->GetEntity()->GetName());
			s_bot.doing = "getting out of the wreck";
			return;
		}
		if (pMyVehicle)
		{
			Fire(pMe, false);
			IVehicleSeat* pSeat = pMyVehicle->GetSeatForPassenger(pMe->GetEntityId());
			// (at a gun with fire held too: the gun spun all the same)
			if (pSeat && pSeat->IsGunner() && !pSeat->IsDriver() && !gEnv->bServer)
				TurretHoldOff(pMyVehicle);
			if (pSeat && pSeat->IsGunner() && !pSeat->IsDriver() && s_bot.fireAtWill)
			{
				VehicleGunner(pMe, pMyVehicle);
				return;
			}
			VehicleFire(pMe, pMyVehicle, false);
			if (s_bot.doing.empty() || s_bot.doing.find("vehicle") == string::npos)
				s_bot.doing.Format("riding in %s", pMyVehicle->GetEntity()->GetName());
			return;
		}

		// ---- the one it follows far off for a while (he drove or ran away
		// while it fought or picked something up here): put next to him; the
		// fight here is not his. It stayed on the beach while the host was
		// 350 m off in the autotester's game of 2026-10-16 (it catches up only
		// when it walks after him)
		{
			static float s_leaderFarSince = -1.0f;
			const bool farOff = follows && pLeader && pLeader->GetHealth() > 0 && !pLeader->GetLinkedVehicle()
				&& Dist2D(pLeader->GetEntity()->GetWorldPos(), pos) > 120.0f;
			if (!farOff)
				s_leaderFarSince = -1.0f;
			else if (s_leaderFarSince < 0.0f)
				s_leaderFarSince = Now();
			else if (Now() - s_leaderFarSince > 10.0f)
			{
				Event("%s %.0f m off for 10 s: put next to him", pLeader->GetEntity()->GetName(), Dist2D(pLeader->GetEntity()->GetWorldPos(), pos));
				Ask(1, pLeader->GetEntity()->GetName());
				s_leaderFarSince = -1.0f;
				// what it did there is over (or it ran back for the gun it
				// was picking up, to the cover it fell back to, the review)
				s_bot.loot = 0;
				s_bot.retreating = false;
				s_bot.haveCover = false;
				s_bot.path.clear();
			}
		}

		// ---- fighting
		const bool fights = s_bot.fireAtWill || s_bot.order == eO_Attack;
		EntityId enemy = fights ? PickEnemy(pMe, eye, s_bot.order == eO_Attack ? 150.0f : 80.0f) : 0;
		// an enemy an objective wants dead (the one its marker is on), within
		// 100 m of the one it follows and none other in its sight: after him
		// (it helps with the objectives, it does not only guard); following
		// as before once he is dead, out of reach, or the leader drove off
		// (in sight he stays the one it goes after: to him while far)
		static EntityId s_chaseTold = 0;
		EntityId chase = 0;
		const bool mayChase = s_bot.fireAtWill && (s_bot.order == eO_Free || s_bot.order == eO_Follow) && pLeader && pLeader->GetHealth() > 0
			&& !pLeader->GetLinkedVehicle() && Dist2D(pLeader->GetEntity()->GetWorldPos(), pos) < HEAVY_LEASH + 10.0f;
		if (mayChase && (!enemy || enemy == s_chase))
		{
			float best = HEAVY_LEASH;
			for (size_t i = 0; i < s_objTargets.size(); ++i)
			{
				IActor* pFoe = s_objTargets[i].vehicle ? 0 : ActorOf(s_objTargets[i].id);
				if (!pFoe || !Hostile(pFoe) || pFoe->GetLinkedVehicle() || (enemy && pFoe->GetEntityId() != enemy))
					continue;
				// (not one it has no line of fire to: another enemy a while)
				std::map<EntityId, float>::const_iterator noLine = s_footNoLineUntil.find(pFoe->GetEntityId());
				if (noLine != s_footNoLineUntil.end() && Now() < noLine->second)
					continue;
				const float fromLead = Dist2D(pFoe->GetEntity()->GetWorldPos(), pLeader->GetEntity()->GetWorldPos());
				if (fromLead < best)
				{
					best = fromLead;
					chase = pFoe->GetEntityId();
				}
			}
		}
		if (chase && chase != s_chaseTold)
		{
			const SObjTarget* pObj = ObjectiveTarget(chase);
			Event("goes after %s: objective %s wants him dead", NameOf(chase), pObj ? pObj->objective.c_str() : "?");
			s_chaseTold = chase;
		}
		s_chase = chase;
		if (chase)
			enemy = chase;
		if (enemy != s_bot.enemy)
		{
			if (s_bot.enemy)
			{
				IActor* pOld = ActorOf(s_bot.enemy);
				if (pOld && pOld->GetHealth() <= 0)
					Event("%s is dead", NameOf(s_bot.enemy));
			}
			if (enemy && enemy != s_bot.lastFought)
				Event("fighting %s", NameOf(enemy));
			if (enemy)
				s_bot.lastFought = enemy;
			s_bot.enemy = enemy;
			// (the cover was for the one before: still one from him? It sat
			// in a cover asked against another soldier and was shot from the
			// side, the user's game of 2026-10-21)
			IActor* pNew = ActorOf(enemy);
			if (pNew && s_bot.haveCover && !s_bot.retreating && Dist2D(s_bot.cover, pos) < 1.5f)
			{
				std::vector<IActor*> him(1, pNew);
				if (!HiddenFrom(pMe, s_bot.cover, s_bot.coverProne ? 0.4f : 1.0f, him))
				{
					s_bot.haveCover = false;
					s_bot.coverAskAt = 0.0f;
					Event("its cover is no cover from %s: another one", pNew->GetEntity()->GetName());
				}
			}
		}
		IActor* pEnemy = ActorOf(enemy);
		bool aiming = false;
		// the best weapon in the hands (a rifle, not the pistol it may have
		// been given)
		ChooseWeapon(pMe, false);
		// out of ammo, or a better weapon lying close: it picks it up
		if (s_bot.order != eO_Hold && Loot(pMe, pos, eye, pEnemy != 0))
			return;
		if (Survive(pMe, pos, eye, pEnemy))
			return;
		// the LAW or C4 at a vehicle: the enemy's, or one an objective wants
		// destroyed
		if (HeavyStep(pMe, pos, eye, s_thinkFrame))
			return;
		// a grenade at enemies standing together or hiding behind cover
		// (not from its cloaked move: a throw costs it 100 energy or all)
		if (!s_bot.cloakEscape && !(pMe->GetNanoSuit() && pMe->GetNanoSuit()->GetMode() == NANOMODE_CLOAK) && GrenadeStep(pMe, pos, eye, pEnemy))
			return;
		// a cover is good for a while (the enemies move)
		if (s_bot.haveCover && Now() - s_bot.coverAt > 20.0f)
			s_bot.haveCover = false;
		if (pEnemy)
		{
			FightStep(pMe, eye, pEnemy);
			aiming = true;
			// shot at, or fighting in the open a few seconds: it takes cover
			// close by and fights from there (it does not stand in the open
			// till it is hit)
			const bool seenNow = Now() - s_bot.enemySeenAt < 1.0f;
			if (!s_bot.haveCover && seenNow)
			{
				if (s_bot.openSince < 0.0f)
					s_bot.openSince = Now();
			}
			else
				s_bot.openSince = -1.0f;
			const bool hitLately = Now() - s_bot.hitAt < 3.0f;
			if (!s_bot.haveCover && (hitLately || (s_bot.openSince >= 0.0f && Now() - s_bot.openSince > 4.0f)))
				AskCover(pEnemy, !hitLately);
			// hit in the open: to cover out of their sight, cloaked, while the
			// energy is there for the way. The armor takes 2 energy a point of
			// damage: two rifle hits and it is gone, and the cloak never came
			// (the user's game of 2026-10-21: no cloak at all, the energy 0 at
			// 78 of 94 hits). Not with one close by it has to shoot
			const bool inCoverNow = s_bot.haveCover && Dist2D(s_bot.cover, pos) < 1.5f;
			CNanoSuit* pFightSuit = pMe->GetNanoSuit();
			const float fightEnergy = pFightSuit ? pFightSuit->GetSuitEnergy() : 0.0f;
			const float toCover = s_bot.haveCover ? Dist2D(s_bot.cover, pos) : 10.0f;
			// (with a cover known - the answer comes a moment after the hit -
			// not to nowhere for 3 s, the review)
			bool cloakOff = Now() - s_bot.hitAt < 2.0f && s_bot.haveCover && !inCoverNow && !s_bot.cloakEscape && !s_bot.retreating && toCover > 2.0f
				&& Now() - s_bot.cloakSince > 6.0f && pEnemy->GetEntity()->GetWorldPos().GetDistance(pos) > 10.0f && fightEnergy >= CloakNeed(toCover) && CanCloak(pMe);
			// (not from one it sees and shoots, its health good: it ran off cloaked
			// at the first hit of one soldier, the user's game of 2026-11-03)
			if (cloakOff && !OldTactics())
			{
				const float health = (float)pMe->GetHealth() / (float)max(1, pMe->GetMaxHealth());
				const SFire fire = FireOn(pMe, eye, 3.0f, health, fightEnergy, pEnemy);
				if (FightsBack(fire, health) && health >= 0.75f)
				{
					TellFightsBack(fire, health, fightEnergy, "cloaking off to a cover");
					cloakOff = false;
					s_fightsBackAt = Now();
				}
			}
			if (cloakOff)
			{
				string why;
				const EntityId by = LastShooter(2.0f);
				why.Format("hit in the open by %s, to cover %.0f m off", by ? NameOf(by) : "one not known yet", toCover);
				StartCloakedMove(pMe, s_bot.cover, why.c_str(), fightEnergy);
			}
			// spotted in the open (the soldiers' meter on it 85 and more) with
			// no cover yet: to cover cloaked before the first hit takes the
			// energy (the co-op server's suit recharges only 3 s after the
			// last hit, 10 a second: under fire it never comes back)
			float spottedBar = 0.0f, vehicleBar = 0.0f;
			const bool spotted = CoopAI::GetStealth(spottedBar, vehicleBar) && spottedBar >= 85.0f;
			// (a cover first: without one it went cloaked nowhere for 3 s, not
			// shooting, again every 6 s, the review)
			if (spotted && !inCoverNow && !s_bot.cloakEscape && !s_bot.retreating && s_bot.openSince >= 0.0f && Now() - s_bot.openSince > 0.5f)
			{
				if (!s_bot.haveCover)
					AskCover(pEnemy, true);
				else if (Now() - s_bot.cloakSince > 6.0f && toCover > 2.0f && pEnemy->GetEntity()->GetWorldPos().GetDistance(pos) > 10.0f
					&& fightEnergy >= CloakNeed(toCover) && CanCloak(pMe))
				{
					string why;
					why.Format("spotted in the open (meter %.0f), to cover %.0f m off", spottedBar, toCover);
					StartCloakedMove(pMe, s_bot.cover, why.c_str(), fightEnergy);
				}
			}
			if (s_bot.cloakEscape && s_bot.cloakGoal.IsZero() && s_bot.haveCover && !s_bot.retreating)
				s_bot.cloakGoal = s_bot.cover;
		}
		else
		{
			s_bot.openSince = -1.0f;
			Fire(pMe, false);
			if (s_bot.order == eO_Attack)
			{
				Event("the attack is over: back to following");
				s_bot.order = eO_Free;
				s_bot.target.clear();
			}
		}

		// ---- moving
		// (holding a place or going to one: a cover close to it; following:
		// one not far from him, unless he is down)
		const bool holdsNear = (s_bot.order == eO_Hold || s_bot.order == eO_Goto) && s_bot.haveSpot && Dist2D(s_bot.cover, s_bot.spot) < 8.0f;
		const bool fightsFromCover = aiming && pEnemy && s_bot.haveCover
			&& (holdsNear || (s_bot.order != eO_Hold && s_bot.order != eO_Goto
				&& (!pLeader || pLeader->GetHealth() <= 0 || Dist2D(s_bot.cover, pLeader->GetEntity()->GetWorldPos()) < 30.0f)));
		// (no enemy picked a moment - the one it fought out of its sight - the
		// fight not over: it stays down in its cover, watching where he was. It
		// went to and fro between its cover by the car and the host each time
		// the gate's gunner was out of its sight, the user's game of 2026-10-26
		// and companion-cover-behind-car)
		const bool holdsCover = !fightsFromCover && !pEnemy && s_bot.haveCover && Dist2D(s_bot.cover, pos) < 4.0f && !CoverByWreck()
			&& (Now() - s_bot.enemySeenAt < 8.0f || Now() - s_bot.hitAt < 8.0f)
			&& s_bot.order != eO_Hold && s_bot.order != eO_Goto && s_bot.order != eO_Attack
			&& (!pLeader || pLeader->GetHealth() <= 0 || Dist2D(s_bot.cover, pLeader->GetEntity()->GetWorldPos()) < 30.0f);
		// (it chose to shoot back where it is: still a moment, not a run to its
		// cover with every burst held by the run's spread, the review)
		const bool standsToFight = !OldTactics() && aiming && pEnemy && !s_bot.cloakEscape && Now() - s_fightsBackAt < 2.0f
			&& Now() - s_bot.enemySeenAt < 1.0f && !(s_bot.haveCover && Dist2D(s_bot.cover, pos) < 1.5f);
		if (standsToFight)
		{
			s_ctl.moveDir.zero();
			s_ctl.sprint = false;
			s_bot.doing.Format("fights back at %s where it stands (health %d)", pEnemy->GetEntity()->GetName(), pMe->GetHealth());
		}
		else if (fightsFromCover)
			FightFromCover(pMe, pos, pEnemy);
		else if (holdsCover)
		{
			if (MoveTo(pMe, s_bot.cover, 0.8f, false, false, ""))
			{
				s_ctl.crouch = !(s_bot.coverProne || Now() < s_bot.proneUntil);
				s_ctl.prone = !s_ctl.crouch;
				if (IActor* pLast = ActorOf(s_bot.lastFought))
					if (pLast->GetHealth() > 0)
						LookAt(eye, pLast->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.2f), 3.0f);
			}
			s_bot.doing.Format("in cover, the fight not over (%s out of sight)", NameOf(s_bot.lastFought));
		}
		else
		switch (s_bot.order)
		{
		case eO_Hold:
			if (s_bot.haveSpot && !MoveTo(pMe, s_bot.spot, 1.5f, false, false, ""))
				s_bot.doing = aiming ? s_bot.doing : string("going back to where it holds");
			else if (!aiming)
				s_bot.doing = "holding the position";
			break;
		case eO_Goto:
			if (MoveTo(pMe, s_bot.spot, 2.0f, true, false, ""))
			{
				Event("arrived: holding there");
				s_bot.order = eO_Hold;
			}
			else if (!aiming)
				s_bot.doing.Format("going to %s", Vec(s_bot.spot).c_str());
			break;
		case eO_Attack:
			if (pEnemy && (pEnemy->GetEntity()->GetWorldPos().GetDistance(pos) > 35.0f || !Visible(pMe, eye, pEnemy->GetEntity(), AimPoint(pEnemy->GetEntity()))))
				MoveTo(pMe, pEnemy->GetEntity()->GetWorldPos(), 20.0f, true, false, "");
			break;
		default:
			// (by the leader's vehicle, the host seats it: it waits there, not
			// walking on up to him seated in it - it climbed onto the car)
			if (Now() - s_boardingAt < 0.5f)
			{
				s_ctl.moveDir.zero();
				break;
			}
			// (after an enemy an objective wants dead: to him while he is out
			// of its sight or farther than 45 m, there it stays - not back to
			// the leader and at him again across one line)
			if (chase && pEnemy)
			{
				if (pEnemy->GetEntity()->GetWorldPos().GetDistance(pos) > 45.0f || Now() - s_bot.enemySeenAt > 1.0f)
					MoveTo(pMe, pEnemy->GetEntity()->GetWorldPos(), 20.0f, true, false, "");
				else
					s_ctl.moveDir.zero();
				s_bot.doing.Format("going after %s (an objective's)", pEnemy->GetEntity()->GetName());
				break;
			}
			if (pLeader && InGame(pLeader) && pLeader->GetHealth() > 0)
			{
				const Vec3 at = pLeader->GetEntity()->GetWorldPos();
				// (up a watchtower, down from one: by its ladder)
				{
					const bool threatened = Now() - s_bot.hitAt < 6.0f || s_bot.retreating || (s_bot.enemy && Now() - s_bot.enemySeenAt < 8.0f);
					if (LadderFollow(pMe, pos, pLeader, threatened || aiming))
						break;
				}
				// (he is up on a roof, a van, a container: up to him or a spot below)
				if (UpStep(pMe, pos, eye, pLeader, aiming, pEnemy))
					break;
				// in a fight it keeps a little more room
				// (runs after him also with an enemy picked when he is far and the enemy
				// out of sight a while, not shot at: in Tank's fights it walked always)
				const bool farRun = !OldMove() && Dist2D(at, pos) > 30.0f && Now() - s_walk.aimSeenAt > 3.0f && Now() - s_bot.hitAt > 3.0f;
				if (!MoveTo(pMe, at, aiming ? 10.0f : 4.0f, !aiming || farRun, true, pLeader->GetEntity()->GetName()))
				{
					if (!aiming)
						s_bot.doing.Format("following %s (%.0f m)", pLeader->GetEntity()->GetName(), Dist2D(at, pos));
				}
				else if (!aiming)
				{
					s_bot.doing.Format("next to %s", pLeader->GetEntity()->GetName());
					// looks where the leader looks
					const Vec3 f = pLeader->GetEntity()->GetWorldRotation().GetColumn1();
					s_ctl.look = true;
					s_ctl.yaw = Yaw(f);
					s_ctl.pitch = 0.0f;
					s_ctl.turnRate = 2.0f;
				}
			}
			else if (!aiming)
				s_bot.doing = "waiting (nobody to follow)";
			break;
		}
		if (aiming && pEnemy && !fightsFromCover)
			Dodge(pos, pEnemy);
		// (where it fights from, for the log)
		if (aiming || s_bot.retreating)
		{
			if (s_bot.retreating)
				;    // (counted in Survive)
			else if (fightsFromCover && Dist2D(s_bot.cover, pos) < 1.5f)
				(s_bot.peekUp ? s_bot.fightPeek : s_bot.fightHidden) += frameTime;
			else
				s_bot.fightOpen += frameTime;
		}
		// (SuitStep: by the guard, as on every way out of here)
		// facing the way it walks when it has nobody to aim at (a climb faces
		// what it climbs, also stepping back for a run)
		// (FaceStep on every way out of here; as before: the follow's only)
		if (OldMove() && !aiming && s_ctl.moveDir.GetLengthSquared() > 0.01f && s_bot.climbUntil <= 0.0f)
		{
			s_ctl.look = true;
			s_ctl.yaw = Yaw(s_ctl.moveDir);
			s_ctl.pitch = 0.0f;
			s_ctl.turnRate = 4.0f;
		}
	}

	// ------------------------------------------------------------------
	// observe: what the companion knows, for the agent
	string Observe()
	{
		CPlayer* pMe = LocalPlayer();
		string j = "{";
		ILevel* pLevel = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
		j += "\"level\":" + Esc(pLevel && pLevel->GetLevelInfo() ? pLevel->GetLevelInfo()->GetName() : "");
		IViewSystem* pView = g_pGame->GetIGameFramework()->GetIViewSystem();
		j += ",\"cutscene\":" + string(pView && pView->IsPlayingCutScene() ? "true" : "false");
		{
			COffHand* pOffHand = OffHand(pMe);
			IEntity* pHeld = pOffHand && pOffHand->GetHeldEntityId() ? gEnv->pEntitySystem->GetEntity(pOffHand->GetHeldEntityId()) : 0;
			j += ",\"held\":" + Esc(pHeld ? pHeld->GetName() : "");
		}
		if (!pMe)
		{
			j += ",\"status\":\"not in a game (connecting to the host...)\"}";
			return j;
		}
		const Vec3 pos = pMe->GetEntity()->GetWorldPos();
		float yaw, pitch;
		ViewAngles(pMe, yaw, pitch);
		int clip = -1, reserve = -1;
		string weapon;
		CurrentWeapon(pMe, &clip, &reserve, &weapon);
		static const char* modes[] = { "speed", "strength", "cloak", "armor" };
		CNanoSuit* pSuit = pMe->GetNanoSuit();
		string s;
		s.Format(",\"me\":{\"name\":%s,\"health\":%d,\"maxHealth\":%d,\"down\":%s,\"suit\":%s,\"energy\":%.0f,\"weapon\":%s,\"clip\":%d,\"reserve\":%d,\"grenades\":%d,\"rockets\":%d,\"c4\":%d,\"position\":%s,\"facing\":%s,\"vehicle\":%s}",
			Esc(pMe->GetEntity()->GetName()).c_str(), pMe->GetHealth(), pMe->GetMaxHealth(), pMe->GetHealth() <= 0 ? "true" : "false",
			Esc(pSuit && pSuit->GetMode() >= 0 && pSuit->GetMode() < 4 ? modes[pSuit->GetMode()] : "none").c_str(), pSuit ? pSuit->GetSuitEnergy() : 0.0f,
			Esc(weapon.c_str()).c_str(), clip, reserve, Grenades(pMe), Rockets(pMe), Charges(pMe), Vec(pos).c_str(), Esc(Compass(pMe->GetViewRotation().GetColumn1())).c_str(),
			pMe->GetLinkedVehicle() ? Esc(pMe->GetLinkedVehicle()->GetEntity()->GetName()).c_str() : "null");
		j += s;
		s.Format(",\"order\":{\"type\":%s,\"leader\":%s,\"target\":%s,\"fireAtWill\":%s,\"doing\":%s}",
			Esc(s_orderNames[s_bot.order]).c_str(), Esc(s_bot.leader.c_str()).c_str(), Esc(s_bot.target.c_str()).c_str(),
			s_bot.fireAtWill ? "true" : "false", Esc(s_bot.doing.c_str()).c_str());
		j += s;
		// players
		j += ",\"teammates\":[";
		bool first = true;
		const Vec3 eye = EyePos(pMe);
		std::vector<std::pair<float, IActor*> > enemies;
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
		{
			if (pActor == pMe)
				continue;
			const Vec3 p = pActor->GetEntity()->GetWorldPos();
			const Vec3 d = p - pos;
			if (pActor->IsPlayer())
			{
				s.Format("%s{\"name\":%s,\"health\":%d,\"down\":%s,\"host\":%s,\"distance\":%.0f,\"direction\":%s,\"bearing\":%.0f,\"vehicle\":%s}",
					first ? "" : ",", Esc(pActor->GetEntity()->GetName()).c_str(), pActor->GetHealth(), IsDown(pActor) ? "true" : "false",
					pActor->GetEntityId() == CoopAI::HostPlayerId() ? "true" : "false", d.GetLength(), Esc(Compass(d)).c_str(),
					RAD2DEG(Wrap(yaw - Yaw(d))), pActor->GetLinkedVehicle() ? Esc(pActor->GetLinkedVehicle()->GetEntity()->GetName()).c_str() : "null");
				j += s;
				first = false;
			}
			else if (Hostile(pActor) && d.GetLength() < 150.0f)
				enemies.push_back(std::make_pair(d.GetLength(), pActor));
		}
		j += "]";
		// enemies, the nearest first
		std::sort(enemies.begin(), enemies.end());
		j += ",\"enemies\":[";
		for (size_t i = 0; i < enemies.size() && i < 10; ++i)
		{
			IActor* pActor = enemies[i].second;
			const Vec3 d = pActor->GetEntity()->GetWorldPos() - pos;
			bool hostile = false;
			int alert = 0;
			CoopAI::GetMirroredAI(pActor->GetEntityId(), hostile, alert);
			const Vec3 aim = AimPoint(pActor->GetEntity());
			s.Format("%s{\"name\":%s,\"distance\":%.0f,\"direction\":%s,\"bearing\":%.0f,\"visible\":%s,\"alerted\":%d,\"vehicle\":%s}",
				i ? "," : "", Esc(pActor->GetEntity()->GetName()).c_str(), enemies[i].first, Esc(Compass(d)).c_str(), RAD2DEG(Wrap(yaw - Yaw(d))),
				Visible(pMe, eye, pActor->GetEntity(), aim) ? "true" : "false", alert,
				pActor->GetLinkedVehicle() ? Esc(pActor->GetLinkedVehicle()->GetEntity()->GetName()).c_str() : "null");
			j += s;
		}
		s.Format("],\"enemiesWithin150m\":%d", (int)enemies.size());
		j += s;
		// vehicles close by
		j += ",\"vehicles\":[";
		first = true;
		IVehicleIteratorPtr vit = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pVehicle = vit->Next())
		{
			IEntity* pEntity = pVehicle->GetEntity();
			const float d = pEntity->GetWorldPos().GetDistance(pos);
			if (pEntity->IsHidden() || d > 50.0f)
				continue;
			int free = 0;
			for (unsigned int i = 1; i <= pVehicle->GetSeatCount(); ++i)
				if (IVehicleSeat* pSeat = pVehicle->GetSeatById((TVehicleSeatId)i))
					free += pSeat->GetPassenger() ? 0 : 1;
			s.Format("%s{\"name\":%s,\"class\":%s,\"distance\":%.0f,\"freeSeats\":%d,\"destroyed\":%s}", first ? "" : ",",
				Esc(pEntity->GetName()).c_str(), Esc(pEntity->GetClass()->GetName()).c_str(), d, free, pVehicle->IsDestroyed() ? "true" : "false");
			j += s;
			first = false;
		}
		j += "]";
		// news since the last look
		j += ",\"events\":[";
		first = true;
		for (size_t i = 0; i < s_events.size(); ++i)
			if (s_events[i].n > s_eventsRead)
			{
				j += (first ? "" : ",") + Esc(s_events[i].text.c_str());
				first = false;
			}
		s_eventsRead = s_eventN;
		j += "],\"chat\":[";
		first = true;
		for (size_t i = 0; i < s_chat.size(); ++i)
			if (s_chat[i].n > s_chatRead)
			{
				j += string(first ? "" : ",") + "{\"from\":" + Esc(s_chat[i].from.c_str()) + ",\"text\":" + Esc(s_chat[i].text.c_str()) + "}";
				first = false;
			}
		s_chatRead = s_chatN;
		j += "]}";
		return j;
	}

	// ------------------------------------------------------------------
	// the bridge: 127.0.0.1:coop_agent_port, a request per line
	SOCKET s_listen = INVALID_SOCKET, s_client = INVALID_SOCKET;
	string s_in, s_out;
	bool s_wsa = false;
	float s_listenRetry = 0.0f;
	bool s_agentConnected = false;
	// a screenshot for a request: the frame after it is kept (not shown), then
	// read. The engine's own ScreenShot crashed the game (an allocation of a
	// negative size); this is the savegame thumbnail's way.
	string s_shotId;
	float s_shotSince = 0.0f;
	int s_shotFrames = 0;

	void Reply(const char* id, const string& json)
	{
		s_out += id;
		s_out += " ";
		s_out += json;
		s_out += "\n";
	}

	string Ok(const char* text)
	{
		return string("{\"ok\":true,\"result\":") + Esc(text) + "}";
	}

	string Fail(const char* text)
	{
		return string("{\"ok\":false,\"error\":") + Esc(text) + "}";
	}

	string Base64(const std::vector<unsigned char>& data)
	{
		static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		string out;
		out.reserve((data.size() + 2) / 3 * 4);
		for (size_t i = 0; i < data.size(); i += 3)
		{
			const unsigned int v = (data[i] << 16) | ((i + 1 < data.size() ? data[i + 1] : 0) << 8) | (i + 2 < data.size() ? data[i + 2] : 0);
			out += t[(v >> 18) & 63];
			out += t[(v >> 12) & 63];
			out += i + 1 < data.size() ? t[(v >> 6) & 63] : '=';
			out += i + 2 < data.size() ? t[v & 63] : '=';
		}
		return out;
	}

	void UpdateShot()
	{
		if (s_shotId.empty())
			return;
		// a frame drawn since the request (Update comes before the drawing)
		if (++s_shotFrames < 2 && Now() - s_shotSince < 5.0f)
			return;
		IRenderer* r = gEnv->pRenderer;
		const int w = r->GetWidth(), h = r->GetHeight();
		std::vector<unsigned char> jpeg;
		if (w > 0 && h > 0 && w <= 4096 && h <= 4096)
		{
			std::vector<unsigned char> rgb((size_t)w * h * 3);
			r->ReadFrameBuffer(&rgb[0], w, w, h, eRB_BackBuffer, false);
			CoopEncodeJpeg(&rgb[0], w, h, 70, jpeg);
		}
		r->EnableSwapBuffers(true);
		if (!jpeg.empty())
			Reply(s_shotId.c_str(), string("{\"ok\":true,\"mime\":\"image/jpeg\",\"data\":\"") + Base64(jpeg) + "\"}");
		else
			Reply(s_shotId.c_str(), Fail("the screenshot could not be taken"));
		s_shotId.clear();
	}

	void SetOrder(EOrder order)
	{
		s_bot.order = order;
		s_bot.stuck = 0;
		s_bot.farSince = -1;
	}

	void Handle(const string& line)
	{
		// "<id> <command> [arguments]"
		const size_t a = line.find(' ');
		const string id = a == string::npos ? line : line.substr(0, a);
		string rest = a == string::npos ? string() : line.substr(a + 1);
		const size_t b = rest.find(' ');
		string cmd = b == string::npos ? rest : rest.substr(0, b);
		string args = b == string::npos ? string() : rest.substr(b + 1);
		cmd.MakeLower();
		args.Trim();
		CPlayer* pMe = LocalPlayer();
		if (cmd == "observe")
			Reply(id.c_str(), "{\"ok\":true,\"result\":" + Observe() + "}");
		else if (cmd == "follow")
		{
			s_bot.leader = args;
			SetOrder(eO_Follow);
			Reply(id.c_str(), Ok(("following " + (args.empty() ? string("the host") : args)).c_str()));
		}
		else if (cmd == "free")
		{
			s_bot.leader.clear();
			s_bot.target.clear();
			s_bot.fireAtWill = true;
			SetOrder(eO_Free);
			Reply(id.c_str(), Ok("playing on its own: following the host, fighting, reviving"));
		}
		else if (cmd == "hold")
		{
			if (pMe)
			{
				s_bot.spot = pMe->GetEntity()->GetWorldPos();
				s_bot.haveSpot = true;
			}
			SetOrder(eO_Hold);
			Reply(id.c_str(), Ok("holding this position"));
		}
		else if (cmd == "goto")
		{
			Vec3 p(ZERO);
			IActor* pWho = 0;
			IEntity* pThing = 0;
			if (sscanf(args.c_str(), "%f %f %f", &p.x, &p.y, &p.z) == 3 || (pWho = ActorByName(args.c_str())) != 0 || (pThing = gEnv->pEntitySystem->FindEntityByName(args.c_str())) != 0)
			{
				if (pWho)
					p = pWho->GetEntity()->GetWorldPos();
				else if (pThing)
					p = pThing->GetWorldPos();
				s_bot.spot = p;
				s_bot.haveSpot = true;
				SetOrder(eO_Goto);
				Reply(id.c_str(), Ok(("going to " + Vec(p)).c_str()));
			}
			else
				Reply(id.c_str(), Fail("goto: x y z, or the name of a player or an object"));
		}
		else if (cmd == "move")
		{
			// meters in a direction: "forward 10", "north 20", "left 5"
			char dir[32] = "";
			float m = 0;
			if (pMe && sscanf(args.c_str(), "%31s %f", dir, &m) == 2)
			{
				float yaw, pitch;
				ViewAngles(pMe, yaw, pitch);
				float a = yaw;
				string d = dir;
				d.MakeLower();
				if (d == "back" || d == "backward") a += gf_PI;
				else if (d == "left") a += gf_PI * 0.5f;
				else if (d == "right") a -= gf_PI * 0.5f;
				else if (d == "north") a = 0;
				else if (d == "south") a = gf_PI;
				else if (d == "west") a = gf_PI * 0.5f;
				else if (d == "east") a = -gf_PI * 0.5f;
				s_bot.spot = pMe->GetEntity()->GetWorldPos() + Vec3(-sinf(a), cosf(a), 0) * m;
				s_bot.haveSpot = true;
				SetOrder(eO_Goto);
				Reply(id.c_str(), Ok(("going to " + Vec(s_bot.spot)).c_str()));
			}
			else
				Reply(id.c_str(), Fail("move: <forward|back|left|right|north|south|east|west> <meters>"));
		}
		else if (cmd == "attack")
		{
			if (!args.empty() && args != "nearest" && !ActorByName(args.c_str()))
				Reply(id.c_str(), Fail(("no soldier called " + args).c_str()));
			else
			{
				s_bot.target = args == "nearest" ? string() : args;
				SetOrder(eO_Attack);
				Reply(id.c_str(), Ok(("attacking " + (s_bot.target.empty() ? string("the nearest enemy") : s_bot.target)).c_str()));
			}
		}
		else if (cmd == "revive")
		{
			s_bot.target = args;
			SetOrder(eO_Revive);
			Reply(id.c_str(), Ok(("reviving " + (args.empty() ? string("the nearest downed teammate") : args)).c_str()));
		}
		else if (cmd == "lean")
		{
			// lean left|right [seconds] | off: held (5 s by default)
			string side = args, secs;
			const int sp = side.find(' ');
			if (sp > 0)
			{
				secs = side.substr(sp + 1);
				side = side.substr(0, sp);
			}
			side.MakeLower();
			const float held = secs.empty() ? 5.0f : (float)atof(secs.c_str());
			if (side != "left" && side != "right" && side != "off")
				Reply(id.c_str(), Fail("lean left|right [seconds] | off"));
			else if (side != "off" && !(held > 0.0f && held <= 60.0f))
				Reply(id.c_str(), Fail("lean: seconds from 0 to 60"));
			else
			{
				if (side == "off")
					s_bot.leanHoldUntil = 0.0f;
				else
				{
					s_bot.leanHoldSide = side == "left" ? -1 : 1;
					s_bot.leanHoldUntil = Now() + held;
				}
				Reply(id.c_str(), Ok(side == "off" ? "not leaning" : (side == "left" ? "leaning left" : "leaning right")));
			}
		}
		else if (cmd == "fire")
		{
			s_bot.fireAtWill = !(args == "off" || args == "0" || args == "hold");
			Reply(id.c_str(), Ok(s_bot.fireAtWill ? "fires at enemies it sees" : "holds fire (unless ordered to attack)"));
		}
		else if (cmd == "say")
		{
			CGameRules* pRules = g_pGame->GetGameRules();
			if (pRules && pMe && !args.empty())
			{
				pRules->SendChatMessage(eChatToAll, pMe->GetEntityId(), 0, args.c_str());
				Reply(id.c_str(), Ok("said"));
			}
			else
				Reply(id.c_str(), Fail("not in a game, or nothing to say"));
		}
		else if (cmd == "grenade" && pMe)
		{
			const int n = Grenades(pMe);
			if (n <= 0)
				Reply(id.c_str(), Fail("it has no grenades"));
			else
			{
				s_gren.ordered = true;
				s_gren.orderTarget = (args.empty() || args == "best") ? string() : args;
				s_gren.orderAt = Now();
				string text;
				text.Format("throws a grenade %s%s as soon as it has a clear throw (%d left)", s_gren.orderTarget.empty() ? "at the best target" : "at ",
					s_gren.orderTarget.c_str(), n);
				Reply(id.c_str(), Ok(text.c_str()));
			}
		}
		else if ((cmd == "law" || cmd == "c4" || cmd == "explosives") && pMe)
		{
			// law|c4|explosives [vehicle|best]: the LAW at it, C4 on it, or
			// whichever fits (an enemy's vehicle or an objective's in reach)
			const int rockets = Rockets(pMe), charges = Charges(pMe);
			const int kind = cmd == "law" ? 1 : cmd == "c4" ? 2 : 0;
			if ((kind == 1 && rockets <= 0) || (kind == 2 && charges <= 0) || rockets + charges <= 0)
				Reply(id.c_str(), Fail(kind == 1 ? "it has no rockets" : kind == 2 ? "it has no C4" : "it has no rockets and no C4"));
			else
			{
				s_heavy.ordered = true;
				s_heavy.orderKind = kind;
				s_heavy.orderTarget = (args.empty() || args == "best") ? string() : args;
				s_heavy.orderAt = Now();
				s_heavy.nextAt = 0.0f;
				string text;
				text.Format("%s %s as soon as it can (%d rocket(s), %d C4; it waits while one of its own is close to it)",
					kind == 1 ? "fires the LAW at" : kind == 2 ? "plants C4 on" : "destroys", s_heavy.orderTarget.empty() ? "the best target" : s_heavy.orderTarget.c_str(), rockets, charges);
				Reply(id.c_str(), Ok(text.c_str()));
			}
		}
		else if (cmd == "detonate" && pMe)
		{
			if (!s_heavy.plantedOn)
				Reply(id.c_str(), Fail("no C4 of its is planted"));
			else
			{
				s_heavy.ordered = true;
				s_heavy.orderKind = 3;
				s_heavy.orderTarget = NameOf(s_heavy.plantedOn);
				s_heavy.orderAt = Now();
				s_heavy.nextAt = 0.0f;
				s_heavy.scanAt = 0.0f;
				string text;
				text.Format("sets off the C4 on %s once 17 m from it and none of its own close to it", NameOf(s_heavy.plantedOn));
				Reply(id.c_str(), Ok(text.c_str()));
			}
		}
		else if (cmd == "grab" && pMe)
		{
			// grab <name|id|nearest>: picks it up and carries it (till "throw"
			// or "drop")
			string what = args;
			what.Trim();
			IEntity* pThing = FindThing(pMe, what);
			if (!pThing)
				Reply(id.c_str(), Fail("grab: no such thing (a name, an id, or nearest within 8 m)"));
			else if (!CoopProps::Eligible(pThing) || !Pickable(pThing))
				Reply(id.c_str(), Fail(string().Format("grab: %s is not a thing to carry", pThing->GetName()).c_str()));
			else if (CoopProps::IsHeld(pThing->GetId()) && !CoopProps::HeldHere(pThing->GetId()))
				Reply(id.c_str(), Fail(string().Format("grab: %s is in somebody else's hands", pThing->GetName()).c_str()));
			else
			{
				s_carry = SCarry();
				s_carry.prop = pThing->GetId();
				s_carry.mode = eC_Grab;
				s_carry.since = Now();
				s_carry.name = pThing->GetName();
				CryLogAlways("[CoopAgent] grab: %s (%u) by the agent", pThing->GetName(), pThing->GetId());
				Reply(id.c_str(), Ok(("going to pick up " + s_carry.name).c_str()));
			}
		}
		else if ((cmd == "throw" || cmd == "drop") && pMe)
		{
			// throw [x y z | name]: from the left hand, toward that or where it
			// looks; drop: puts it down
			COffHand* pOffHand = OffHand(pMe);
			const EntityId held = pOffHand && (pOffHand->GetOffHandState() & eOHS_HOLDING_OBJECT) ? pOffHand->GetHeldEntityId() : 0;
			if (!held)
				Reply(id.c_str(), Fail((cmd + ": nothing in the left hand").c_str()));
			else
			{
				Vec3 at(ZERO);
				string where = args;
				where.Trim();
				if (cmd == "throw" && !where.empty())
				{
					float x, y, z;
					if (sscanf(where.c_str(), "%f %f %f", &x, &y, &z) == 3)
						at.Set(x, y, z);
					else if (IEntity* pTo = gEnv->pEntitySystem->FindEntityByName(where.c_str()))
						at = Middle(pTo);
				}
				IEntity* pHeld = gEnv->pEntitySystem->GetEntity(held);
				s_carry.prop = held;
				s_carry.mode = cmd == "throw" ? eC_Throw : eC_Drop;
				s_carry.since = Now();
				s_carry.at = at;
				s_carry.name = pHeld ? pHeld->GetName() : "?";
				CryLogAlways("[CoopAgent] %s: %s by the agent", cmd.c_str(), s_carry.name.c_str());
				Reply(id.c_str(), Ok(((cmd == "throw" ? "throwing " : "dropping ") + s_carry.name).c_str()));
			}
		}
		else if (cmd == "use" && pMe)
		{
			Press(pMe, g_pGame->Actions().use, true);
			Press(pMe, g_pGame->Actions().use, false);
			Reply(id.c_str(), Ok("used what is in front"));
		}
		else if (cmd == "weapon" && pMe)
		{
			if (args.empty() || args == "next")
			{
				Press(pMe, g_pGame->Actions().nextitem, true);
				Press(pMe, g_pGame->Actions().nextitem, false);
			}
			else if (pMe->GetLinkedVehicle() || pMe->IsSwimming() || pMe->ShouldSwim())
			{
				Reply(id.c_str(), Fail(pMe->GetLinkedVehicle() ? "weapon: not in a vehicle's seat" : "weapon: not while swimming (the fists only)"));
				return;
			}
			else
				pMe->SelectItemByName(args.c_str(), true);
			string name;
			CurrentWeapon(pMe, 0, 0, &name);
			Reply(id.c_str(), Ok(("weapon: " + name).c_str()));
		}
		else if (cmd == "suit" && pMe && pMe->GetNanoSuit())
		{
			string m = args;
			m.Trim();
			m.MakeLower();
			if (m != "speed" && m != "strength" && m != "cloak" && m != "armor" && m != "auto")
			{
				Reply(id.c_str(), Fail("suit: speed, strength, cloak, armor or auto"));
				return;
			}
			ENanoMode mode = m == "speed" ? NANOMODE_SPEED : m == "strength" ? NANOMODE_STRENGTH : m == "cloak" ? NANOMODE_CLOAK : NANOMODE_DEFENSE;
			CNanoSuit* pSuit = pMe->GetNanoSuit();
			if (m == "cloak" && pSuit->GetSuitEnergy() <= 21.0f)
			{
				Reply(id.c_str(), Fail(string().Format("not enough energy to cloak (%.0f)", pSuit->GetSuitEnergy())));
				return;
			}
			if (m == "auto")
				s_bot.suitHoldUntil = 0.0f;
			else if (pSuit->GetMode() != mode && !pSuit->SetMode(mode))
			{
				Reply(id.c_str(), Fail(string().Format("the suit refused %s (modes given: speed %d strength %d cloak %d armor %d)", m.c_str(),
					(int)pSuit->IsModeActive(NANOMODE_SPEED), (int)pSuit->IsModeActive(NANOMODE_STRENGTH), (int)pSuit->IsModeActive(NANOMODE_CLOAK),
					(int)pSuit->IsModeActive(NANOMODE_DEFENSE)).c_str()));
				return;
			}
			// (kept 20 s, the companion's own choice after that; "auto": at once;
			// a refused mode holds nothing)
			if (m != "auto")
				s_bot.suitHoldUntil = Now() + 20.0f;
			CryLogAlways("[CoopAgent] suit: %s by the agent (energy %.0f)", m.c_str(), pSuit->GetSuitEnergy());
			Reply(id.c_str(), Ok(("suit: " + m).c_str()));
		}
		else if (cmd == "screenshot")
		{
			if (!s_shotId.empty())
				Reply(id.c_str(), Fail("a screenshot is being taken"));
			else if (!gEnv->pRenderer || gEnv->pRenderer->GetRenderType() == eRT_Null)
				Reply(id.c_str(), Fail("the companion's game runs without graphics (to stay light and next to a fullscreen game): no picture, observe tells what it sees"));
			else
			{
				gEnv->pRenderer->EnableSwapBuffers(false);
				s_shotId = id;
				s_shotSince = Now();
				s_shotFrames = 0;
			}
		}
		else if (cmd == "ping")
			Reply(id.c_str(), Ok("pong"));
		else
			Reply(id.c_str(), Fail(("unknown command " + cmd).c_str()));
	}

	void CloseClient()
	{
		if (s_client != INVALID_SOCKET)
			closesocket(s_client);
		s_client = INVALID_SOCKET;
		s_in.clear();
		// a screenshot no one waits for any more: the frames are shown again
		if (!s_shotId.empty())
		{
			gEnv->pRenderer->EnableSwapBuffers(true);
			s_shotId.clear();
		}
		s_out.clear();
		if (s_agentConnected)
			CryLogAlways("[CoopAgent] the AI agent left");
		s_agentConnected = false;
	}

	// %LOCALAPPDATA%\CrysisCoop\companion\agent.port: "<port> <process>" of the
	// companion's game, for CrysisCoop.exe -coop_mcp to find it (the system may
	// keep the usual port from this program: a block of ports is reserved)
	// %LOCALAPPDATA%\CrysisCoop\companion\host_ready: the host's process id,
	// there while the host's game is ready for the companion to join (not
	// while it loads a level or a checkpoint). The companion's game starts
	// with the host's level and waits for it, so its own start (half a
	// minute) is done by then.
	// seconds since this game's process started (for the companion's log)
	float Uptime()
	{
		FILETIME created, exited, kernel, user, now;
		if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
			return 0.0f;
		GetSystemTimeAsFileTime(&now);
		const ULONGLONG a = ((ULONGLONG)created.dwHighDateTime << 32) | created.dwLowDateTime;
		const ULONGLONG b = ((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
		return (float)((b - a) / 10000000.0);
	}

	// %LOCALAPPDATA%\CrysisCoop: the companion's profile and files; the
	// autotester's games have their own (COOP_AUTOTEST_DIR), so a test never
	// touches the player's companion nor ends it as a leftover
	std::wstring CompanionBase()
	{
		wchar_t dir[MAX_PATH] = L"";
		if (GetEnvironmentVariableW(L"COOP_AUTOTEST_DIR", dir, MAX_PATH) && dir[0])
			return dir;
		GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
		return std::wstring(dir) + L"\\CrysisCoop";
	}

	std::wstring ReadyFile()
	{
		return CompanionBase() + L"\\companion\\host_ready";
	}

	std::wstring PortFile()
	{
		return CompanionBase() + L"\\companion\\agent.port";
	}

	void UpdateBridge()
	{
		const int port = s_pPort->GetIVal();
		if (port <= 0)
			return;
		if (!s_wsa)
		{
			WSADATA data;
			s_wsa = WSAStartup(MAKEWORD(2, 2), &data) == 0;
			if (!s_wsa)
				return;
		}
		if (s_listen == INVALID_SOCKET)
		{
			if (Now() < s_listenRetry)
				return;
			s_listenRetry = Now() + 5.0f;
			// the usual port, or any free one when the system keeps it
			SOCKET s = INVALID_SOCKET;
			int actual = 0, error = 0;
			for (int attempt = 0; attempt < 2 && s == INVALID_SOCKET; ++attempt)
			{
				s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
				sockaddr_in addr = {};
				addr.sin_family = AF_INET;
				addr.sin_port = htons((u_short)(attempt ? 0 : port));
				addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
				BOOL exclusive = TRUE;
				if (s != INVALID_SOCKET)
					setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&exclusive, sizeof(exclusive));
				u_long nonBlocking = 1;
				int len = sizeof(addr);
				if (s == INVALID_SOCKET || bind(s, (sockaddr*)&addr, sizeof(addr)) != 0 || listen(s, 2) != 0 || ioctlsocket(s, FIONBIO, &nonBlocking) != 0
					|| getsockname(s, (sockaddr*)&addr, &len) != 0)
				{
					error = WSAGetLastError();
					if (s != INVALID_SOCKET)
						closesocket(s);
					s = INVALID_SOCKET;
					continue;
				}
				actual = ntohs(addr.sin_port);
			}
			if (s == INVALID_SOCKET)
			{
				CryLogAlways("[CoopAgent] cannot listen on 127.0.0.1 (error %d): the AI agent cannot connect", error);
				return;
			}
			s_listen = s;
			if (FILE* f = _wfopen(PortFile().c_str(), L"wb"))
			{
				fprintf(f, "%d %u", actual, (unsigned)GetCurrentProcessId());
				fclose(f);
			}
			CryLogAlways("[CoopAgent] AI agents connect to 127.0.0.1:%d (CrysisCoop.exe -coop_mcp)%s", actual, actual != port ? " (the usual port is taken: found through agent.port)" : "");
		}
		SOCKET c = accept(s_listen, 0, 0);
		if (c != INVALID_SOCKET)
		{
			CloseClient();
			u_long nonBlocking = 1;
			ioctlsocket(c, FIONBIO, &nonBlocking);
			s_client = c;
			s_agentConnected = true;
			CryLogAlways("[CoopAgent] an AI agent connected");
		}
		if (s_client == INVALID_SOCKET)
			return;
		char buf[4096];
		for (;;)
		{
			const int got = recv(s_client, buf, sizeof(buf), 0);
			if (got > 0)
			{
				s_in.append(buf, got);
				if (s_in.size() > 65536)
				{
					CloseClient();
					return;
				}
				continue;
			}
			if (got == 0 || WSAGetLastError() != WSAEWOULDBLOCK)
			{
				CloseClient();
				return;
			}
			break;
		}
		for (size_t nl = s_in.find('\n'); nl != string::npos; nl = s_in.find('\n'))
		{
			string line = s_in.substr(0, nl);
			s_in.erase(0, nl + 1);
			line.TrimRight("\r");
			if (!line.empty())
				Handle(line);
		}
		UpdateShot();
		while (!s_out.empty())
		{
			const int sent = send(s_client, s_out.c_str(), (int)(std::min)(s_out.size(), (size_t)65536), 0);
			if (sent > 0)
			{
				s_out.erase(0, sent);
				continue;
			}
			if (sent < 0 && WSAGetLastError() != WSAEWOULDBLOCK)
				CloseClient();
			break;
		}
	}

	// ------------------------------------------------------------------
	// the companion's game: light, silent, joined to the host, gone with it
	HANDLE s_parent = 0;

	// The game's client does not reach a server on the same PC at the
	// server's own port (both are the game's UDP port): nothing came back.
	// A small relay on this PC in between, as the friends' tunnel does: the
	// game talks to a port of its own here, forwarded to the host's.
	struct SLocalProxy
	{
		SOCKET game, host;
		sockaddr_in gameAddr, hostAddr;
		volatile bool haveGame, stop;
		HANDLE thread;
		int port;
		volatile LONG toHost, toGame, loggedHost, loggedGame;
		volatile LONG bytesToHost, bytesToGame, bigToHost, bigToGame;
		volatile LONG dropBig;    // testing: the host's packets over 100 bytes are dropped (a join that stalls)
		SLocalProxy(): game(INVALID_SOCKET), host(INVALID_SOCKET), haveGame(false), stop(false), thread(0), port(0), toHost(0), toGame(0), loggedHost(0), loggedGame(0), bytesToHost(0), bytesToGame(0), bigToHost(0), bigToGame(0), dropBig(0) {}
	} s_proxy;

	DWORD WINAPI ProxyThread(void*)
	{
		static char buf[65536];
		while (!s_proxy.stop)
		{
			fd_set r;
			FD_ZERO(&r);
			FD_SET(s_proxy.game, &r);
			FD_SET(s_proxy.host, &r);
			timeval tv = { 0, 200000 };
			if (select(0, &r, 0, 0, &tv) <= 0)
				continue;
			if (FD_ISSET(s_proxy.game, &r))
			{
				sockaddr_in from;
				int len = sizeof(from);
				const int n = recvfrom(s_proxy.game, buf, sizeof(buf), 0, (sockaddr*)&from, &len);
				if (n > 0)
				{
					s_proxy.gameAddr = from;
					s_proxy.haveGame = true;
					sendto(s_proxy.host, buf, n, 0, (const sockaddr*)&s_proxy.hostAddr, sizeof(s_proxy.hostAddr));
					InterlockedIncrement(&s_proxy.toHost);
					s_proxy.bytesToHost += n;
					if (n > s_proxy.bigToHost)
						s_proxy.bigToHost = n;
				}
			}
			if (FD_ISSET(s_proxy.host, &r))
			{
				const int n = recvfrom(s_proxy.host, buf, sizeof(buf), 0, 0, 0);
				if (n > 100 && s_proxy.dropBig)
					continue;
				if (n > 0 && s_proxy.haveGame)
				{
					sendto(s_proxy.game, buf, n, 0, (const sockaddr*)&s_proxy.gameAddr, sizeof(s_proxy.gameAddr));
					InterlockedIncrement(&s_proxy.toGame);
					s_proxy.bytesToGame += n;
					if (n > s_proxy.bigToGame)
						s_proxy.bigToGame = n;
				}
			}
		}
		return 0;
	}

	SOCKET LocalUdp()
	{
		SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		if (s == INVALID_SOCKET)
			return s;
		sockaddr_in addr = {};
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (bind(s, (sockaddr*)&addr, sizeof(addr)) != 0)
		{
			closesocket(s);
			return INVALID_SOCKET;
		}
		// a closed port's ICMP answer must not end the socket's reads
		BOOL off = FALSE;
		DWORD got = 0;
		WSAIoctl(s, _WSAIOW(IOC_VENDOR, 12), &off, sizeof(off), 0, 0, &got, 0, 0);    // SIO_UDP_CONNRESET
		return s;
	}

	// the relay ended: the next ProxyPort makes a new one (new ports on both
	// sides: the host may hold on to a stuck channel of the old address)
	void RenewProxy()
	{
		if (s_proxy.thread)
		{
			s_proxy.stop = true;
			WaitForSingleObject(s_proxy.thread, 2000);
			CloseHandle(s_proxy.thread);
		}
		if (s_proxy.game != INVALID_SOCKET)
			closesocket(s_proxy.game);
		if (s_proxy.host != INVALID_SOCKET)
			closesocket(s_proxy.host);
		s_proxy.game = s_proxy.host = INVALID_SOCKET;
		s_proxy.thread = 0;
		s_proxy.stop = false;
		s_proxy.haveGame = false;
		s_proxy.port = 0;
		s_proxy.toHost = s_proxy.toGame = s_proxy.loggedHost = s_proxy.loggedGame = 0;
		s_proxy.bytesToHost = s_proxy.bytesToGame = s_proxy.bigToHost = s_proxy.bigToGame = 0;
	}

	// the port the game connects to (0: none)
	int ProxyPort(int hostPort)
	{
		if (s_proxy.thread)
			return s_proxy.port;
		if (!s_wsa)
		{
			WSADATA data;
			s_wsa = WSAStartup(MAKEWORD(2, 2), &data) == 0;
		}
		s_proxy.game = LocalUdp();
		s_proxy.host = LocalUdp();
		if (s_proxy.game == INVALID_SOCKET || s_proxy.host == INVALID_SOCKET)
			return 0;
		sockaddr_in me;
		int len = sizeof(me);
		getsockname(s_proxy.game, (sockaddr*)&me, &len);
		s_proxy.port = ntohs(me.sin_port);
		memset(&s_proxy.hostAddr, 0, sizeof(s_proxy.hostAddr));
		s_proxy.hostAddr.sin_family = AF_INET;
		s_proxy.hostAddr.sin_port = htons((u_short)hostPort);
		s_proxy.hostAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		s_proxy.thread = CreateThread(0, 0, ProxyThread, 0, 0, 0);
		CryLogAlways("[CoopAgent] 127.0.0.1:%d leads to the host's game at 127.0.0.1:%d", s_proxy.port, hostPort);
		return s_proxy.thread ? s_proxy.port : 0;
	}
	float s_nextConnect = -1.0f, s_nextParentCheck = 0.0f;

	DWORD WINAPI WatchHost(void*)
	{
		WaitForSingleObject(s_parent, INFINITE);
		TerminateProcess(GetCurrentProcess(), 0);
		return 0;
	}

	// %LOCALAPPDATA%\CrysisCoop\companion\companion.pid: the host ends a
	// companion left over from before (see StopLeftover)
	std::wstring PidFile()
	{
		return CompanionBase() + L"\\companion\\companion.pid";
	}

	void WritePidFile()
	{
		if (FILE* f = _wfopen(PidFile().c_str(), L"wb"))
		{
			fprintf(f, "%u", (unsigned)GetCurrentProcessId());
			fclose(f);
		}
	}
	bool s_windowPlaced = false;

	// Out of sight: to the left of all screens. Hidden or minimized, the game
	// all but stopped its frames (it sees no window to draw); there it draws
	// as usual. No taskbar button, never the active window.
	void PutAway(HWND hWnd)
	{
		const LONG style = (GetWindowLongA(hWnd, GWL_EXSTYLE) | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE) & ~WS_EX_APPWINDOW;
		const bool visible = IsWindowVisible(hWnd) != 0;
		if (style != GetWindowLongA(hWnd, GWL_EXSTYLE))
		{
			if (visible)
				ShowWindow(hWnd, SW_HIDE);
			SetWindowLongA(hWnd, GWL_EXSTYLE, style);
		}
		RECT r;
		GetWindowRect(hWnd, &r);
		const int x = GetSystemMetrics(SM_XVIRTUALSCREEN) - (r.right - r.left) - 100;
		SetWindowPos(hWnd, HWND_BOTTOM, x, GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
	}
	LARGE_INTEGER s_frameStart = {};

	BOOL CALLBACK FindGameWindow(HWND hWnd, LPARAM lParam)
	{
		// the game's window: the thread's top-level window with a size
		RECT r;
		if (!GetParent(hWnd) && GetWindowRect(hWnd, &r) && r.right - r.left > 100)
		{
			*(HWND*)lParam = hWnd;
			return FALSE;
		}
		return TRUE;
	}

	// ---- the breaks it makes again while it joins. The host's game keeps
	// every break (those its load made again too) and a game that joins makes
	// each again, one after another; one it cannot make the same is given up
	// after g_breaktimeoutframes frames (the host's 140, synced to this game).
	// The companion's game makes about one frame a second while it joins:
	// the glass of a house a palm tree fell on right after a load (the user's
	// save of 2026-10-14 with coop_load_ids 1) held it more than two minutes
	// and the host told the player it cannot join. A break it can make is
	// made within two frames (35 of 36 in the first, measured): while its
	// level loads one waits JOIN_BREAK_FRAMES frames. (A joining game may
	// change only a cvar the host does not sync; that flag at the connect,
	// while the host's cvars come, cut the connection: "Disconnect ...
	// cause=25". So only once the level loads, both back after)
	// (That one frame a second was CrySystem's background pause, left out
	// while a client joins now: see below)
	bool s_joining = false;            // from the connect until its level is loaded
	bool s_streamBroke = false;        // the channel ended with its stream broken while it joined (OnDisconnected)
	const UINT EXIT_JOIN_BROKE = 4;    // its game's exit code then
	const UINT EXIT_JOIN_STALLED = 3;  // ... the join stalled 3 times
	const int JOIN_BREAK_FRAMES = 3;
	ICVar* s_pBreakTimeout = 0;
	int s_hostBreakTimeout = 140;      // the host's value
	int s_breakTimeoutFlags = 0;       // the cvar's own flags
	bool s_joinBreakTimeout = false;   // JOIN_BREAK_FRAMES while its level loads

	void UpdateBreakTimeout(bool loading)
	{
		if (!s_pBreakTimeout)
		{
			s_pBreakTimeout = gEnv->pConsole->GetCVar("g_breaktimeoutframes");
			if (!s_pBreakTimeout)
				return;
		}
		if (!loading)
		{
			if (s_joinBreakTimeout)
			{
				s_joinBreakTimeout = false;
				s_pBreakTimeout->Set(s_hostBreakTimeout);
				s_pBreakTimeout->SetFlags(s_breakTimeoutFlags);
				CryLogAlways("[CoopAgent] its level loaded: a break it makes again waits %d frames again (%d now)", s_hostBreakTimeout, s_pBreakTimeout->GetIVal());
			}
			return;
		}
		if (!s_joinBreakTimeout)
		{
			s_joinBreakTimeout = true;
			s_hostBreakTimeout = s_pBreakTimeout->GetIVal();
			s_breakTimeoutFlags = s_pBreakTimeout->GetFlags();
			s_pBreakTimeout->SetFlags(s_breakTimeoutFlags | VF_NOT_NET_SYNCED);
			s_pBreakTimeout->Set(std::min(JOIN_BREAK_FRAMES, s_hostBreakTimeout));
			CryLogAlways("[CoopAgent] its level loads: a break it makes again waits %d frames (now %d; the host's game %d)",
				JOIN_BREAK_FRAMES, s_pBreakTimeout->GetIVal(), s_hostBreakTimeout);
		}
		// (the host's value again: ours)
		else if (s_pBreakTimeout->GetIVal() > JOIN_BREAK_FRAMES)
		{
			s_hostBreakTimeout = s_pBreakTimeout->GetIVal();
			s_pBreakTimeout->Set(JOIN_BREAK_FRAMES);
		}
	}

	// ---- the background pause. CSystem::Update (CrySystem 6156) pauses a game
	// whose window is not the active one while gEnv->bMultiplayer is false
	// (single player's pause: up to 10 x Sleep(100) a frame, so one frame a
	// second). A coop client loads its level with the flag false (CoopAI,
	// coop_sp_world), until it is in: the AI companion (its window is never
	// the active one) and a friend at another window made one frame a second
	// while they joined, and a break of the host's they could not make again
	// held them 140 frames = 140 s each; a friend was not in after 300 s
	// (2026-10-15). A host plays with the flag false only with coop_sp_world 1
	// (the default 2 sets it again once the level has loaded): its game made
	// one frame a second as soon as its window was not the active one, and the
	// friends' world stood still. A network game does not pause: while a
	// client loads, or a server runs its level as single player, the call
	// goes through NoPauseInCoop and is left out
	const unsigned PAUSE_CALL_RVA = 0x4C56D;    // CrySystem 6156, CSystem::Update: "mov ecx,esi; call" (E8) the pause, thiscall, no arguments
	const unsigned PAUSE_RVA = 0x4B890;
	const unsigned char PAUSE_START[13] = { 0x83, 0xEC, 0x24, 0x56, 0x8B, 0xF1, 0x80, 0xBE, 0x3F, 0x05, 0x00, 0x00, 0x00 };  // sub esp,24h; push esi; mov esi,ecx; cmp byte ptr [esi+53Fh],0
	DWORD s_pause = 0;              // CrySystem's own function
	bool s_pauseLeftOut = false;    // logged since the window stopped being the active one
	int s_framesInactive = 0;       // testing (coop_test_framelog): frames whose window was not the active one
	int s_framesPaused = 0;         // ... and that went into CrySystem's pause

	bool __cdecl SkipPause()
	{
		const bool inactive = gEnv->pRenderer && GetActiveWindow() != (HWND)gEnv->pRenderer->GetHWND();
		if (inactive)
			++s_framesInactive;
		const bool joins = CoopAI::ClientLoadsAsSinglePlayer();
		if (!joins && !CoopAI::ServerRunsAsSinglePlayer())
		{
			s_pauseLeftOut = false;
			if (inactive && !gEnv->bMultiplayer)
				++s_framesPaused;
			return false;
		}
		if (!inactive)
			s_pauseLeftOut = false;
		else if (!s_pauseLeftOut)
		{
			s_pauseLeftOut = true;
			CryLogAlways(joins ? "[CoopAgent] this game joins and its window is not the active one: no background pause"
				: "[CoopAgent] this game hosts a coop game and its window is not the active one: no background pause");
		}
		return true;
	}

	__declspec(naked) void NoPauseInCoop()
	{
		__asm
		{
			push ecx
			call SkipPause
			pop ecx
			test al, al
			jnz skip
			jmp dword ptr [s_pause]
		skip:
			ret
		}
	}

	void PatchPause()
	{
		if (s_pause)
			return;
		HMODULE h = GetModuleHandleA("CrySystem.dll");
		unsigned char* p = h ? (unsigned char*)h + PAUSE_CALL_RVA : 0;
		const DWORD own = (DWORD)h + PAUSE_RVA;
		if (!p || p[-2] != 0x8B || p[-1] != 0xCE || p[0] != 0xE8 || (DWORD)(p + 5) + *(int*)(p + 1) != own
			|| memcmp((const void*)own, PAUSE_START, sizeof(PAUSE_START)))
		{
			CryLogAlways("[CoopAgent] the background pause is not left out in coop games (another CrySystem.dll)");
			return;
		}
		DWORD old = 0;
		if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old))
			return;
		s_pause = own;
		*(int*)(p + 1) = (int)((DWORD)&NoPauseInCoop - (DWORD)(p + 5));
		VirtualProtect(p, 5, old, &old);
		FlushInstructionCache(GetCurrentProcess(), p, 5);
		CryLogAlways("[CoopAgent] the background pause is left out while this game joins or hosts a coop game");
	}

	// testing (coop_test_framelog 1): this game's frames a second, also while
	// it loads or joins (the freeze log leaves those out). Counted at the
	// frame's end on the real clock: a joining game's timer is set to the
	// server's
	void LogFrames()
	{
		static CTimeValue s_since;
		static int s_frames = 0;
		if (!s_pFrameLog || !s_pFrameLog->GetIVal())
		{
			s_since.SetValue(0);
			return;
		}
		const CTimeValue now = gEnv->pTimer->GetAsyncTime();
		if (!s_since.GetValue())
		{
			s_since = now;
			s_frames = 0;
			s_framesInactive = s_framesPaused = 0;
			return;
		}
		++s_frames;
		const float sec = (now - s_since).GetSeconds();
		if (sec >= 5.0f)
		{
			CryLogAlways("[CoopFrames] %.1f frames a second (%d in %.1f s)%s; window not the active one in %d, background pause in %d",
				s_frames / sec, s_frames, sec, CoopAI::LevelLoading() ? ", its level loads" : "", s_framesInactive, s_framesPaused);
			s_since = now;
			s_frames = 0;
			s_framesInactive = s_framesPaused = 0;
		}
	}

	float s_lastJoinStep = -1.0f;      // the host: a channel's last step on its way into the game

	// a channel on its way into the game: each change of its state, with the
	// time (where a join waits; nothing more once it is in the game)
	void LogChannels()
	{
		static float s_lookAt = 0.0f;
		if (RealNow() < s_lookAt)
			return;
		s_lookAt = RealNow() + 0.1f;
		struct SSeen { int state, code, connection, time, transition; float since; };
		static std::map<int, SSeen> s_seen;
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		const bool server = gEnv->bServer && g_pGame->GetGameRules();
		for (int id = 0; id <= (server ? 64 : 0); ++id)
		{
			INetChannel* pChannel = id ? pFramework->GetNetChannel((uint16)id) : (gEnv->bServer ? 0 : pFramework->GetClientChannel());
			if (!pChannel || pChannel->IsLocal())
			{
				s_seen.erase(id);
				continue;
			}
			const SSeen now = { (int)pChannel->GetContextViewState(), pChannel->GetContextViewStateDebugCode(), (int)pChannel->GetChannelConnectionState(),
				pChannel->IsTimeReady() ? 1 : 0, pChannel->IsInTransition() ? 1 : 0, RealNow() };
			std::map<int, SSeen>::iterator it = s_seen.find(id);
			const bool first = it == s_seen.end();
			if (first)
				it = s_seen.insert(std::make_pair(id, now)).first;
			SSeen& seen = it->second;
			if (!first && seen.state >= eCVS_InGame && now.state >= eCVS_InGame)
				continue;
			if (first || seen.state != now.state || seen.code != now.code || seen.connection != now.connection || seen.time != now.time || seen.transition != now.transition)
			{
				CryLogAlways("[CoopJoin] channel %d (%s): state %d code %d connection %d time ready %d in transition %d, %.1f s after it came",
					id, pChannel->GetName(), now.state, now.code, now.connection, now.time, now.transition, RealNow() - seen.since);
				const float since = seen.since;
				seen = now;
				seen.since = since;
				s_lastJoinStep = Now();
			}
		}
	}

	// testing (COOP_TEST_CVAR_COUNT=1 in the environment): each 5 s how often each
	// console variable changed, and this game's time of day
	struct SCvarCounter : public IConsoleVarSink
	{
		std::map<string, int> counts;
		virtual bool OnBeforeVarChange(ICVar* pVar, const char* sNewValue) { return true; }
		virtual void OnAfterVarChange(ICVar* pVar) { ++counts[pVar->GetName()]; }
	} s_cvarCounter;

	void LogCvarChanges()
	{
		static const bool s_on = getenv("COOP_TEST_CVAR_COUNT") != 0;
		static float s_at = 0.0f;
		if (!s_on || RealNow() < s_at)
			return;
		if (!s_at)
			gEnv->pConsole->AddConsoleVarSink(&s_cvarCounter);
		s_at = RealNow() + 5.0f;
		string text;
		for (std::map<string, int>::const_iterator it = s_cvarCounter.counts.begin(); it != s_cvarCounter.counts.end(); ++it)
		{
			string one;
			one.Format(" %s %d", it->first.c_str(), it->second);
			text += one;
		}
		s_cvarCounter.counts.clear();
		ITimeOfDay* pTOD = gEnv->p3DEngine ? gEnv->p3DEngine->GetTimeOfDay() : 0;
		ITimeOfDay::SAdvancedInfo info;
		if (pTOD)
			pTOD->GetAdvancedInfo(info);
		CryLogAlways("[CoopJoin] time of day %.3f h, speed %.4f; console variables changed in 5 s:%s", pTOD ? pTOD->GetTime() : -1.0f, pTOD ? info.fAnimSpeed : 0.0f, text.c_str());
	}

	void UpdateCompanionGame()
	{
		// the window: named, and out of sight (the host does it too, at once)
		if (!s_windowPlaced)
		{
			HWND hWnd = 0;
			EnumThreadWindows(GetCurrentThreadId(), FindGameWindow, (LPARAM)&hWnd);
			if (hWnd)
			{
				s_windowPlaced = true;
				SetWindowTextA(hWnd, "Crysis Coop - AI companion");
				PutAway(hWnd);
			}
		}
		// the first connect once the network service and the host are ready
		// (both are checked below)
		if (s_nextConnect < 0)
		{
			s_nextConnect = Now();
			CryLogAlways("[CoopAgent] the game is up, %.0f s after its start", Uptime());
		}
		// the host's game is gone: so is this one, at once. A thread waits for
		// it: the game's own loop hung two minutes over the lost connection
		// first, and a second companion found the first still there
		if (s_pParent->GetIVal() && !s_parent)
		{
			s_parent = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)s_pParent->GetIVal());
			if (!s_parent)
			{
				CryLogAlways("[CoopAgent] the host's game is gone: quitting");
				TerminateProcess(GetCurrentProcess(), 0);
			}
			CloseHandle(CreateThread(0, 0, WatchHost, 0, 0, 0));
			WritePidFile();
		}
		// what went through the relay here (the log, now and then)
		static float s_proxyLogAt = 0.0f;
		static int s_proxyLogs = 0;
		if (s_proxy.thread && Now() >= s_proxyLogAt && (s_proxy.toHost != s_proxy.loggedHost || s_proxy.toGame != s_proxy.loggedGame))
		{
			s_proxyLogAt = Now() + (++s_proxyLogs < 10 ? 1.0f : 60.0f);
			s_proxy.loggedHost = s_proxy.toHost;
			s_proxy.loggedGame = s_proxy.toGame;
			CryLogAlways("[CoopAgent] relay here: %d packets to the host, %d back", (int)s_proxy.toHost, (int)s_proxy.toGame);
		}
		// into the host's game (again, after the host loaded a checkpoint)
		const int port = s_pJoin->GetIVal();
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		// the game's network service (the key check on connecting needs it):
		// the multiplayer menu starts it in a player's game, nothing here does
		static bool s_serviceLogged = false;
		INetworkServicePtr pService = port > 0 ? gEnv->pNetwork->GetService("GameSpy") : INetworkServicePtr();
		const bool serviceReady = !pService || pService->GetState() != eNSS_Initializing;
		if (pService && serviceReady && !s_serviceLogged)
		{
			s_serviceLogged = true;
			CryLogAlways("[CoopAgent] the network service is ready (state %d), %.0f s after the start", (int)pService->GetState(), Uptime());
		}
		// the network's stream broke while it joined ("Failed ReconfigureObject 1",
		// "Malformed packet"): the host's game has something this one cannot take.
		// The host starts its game anew and says so; a new game gets in once that
		// is gone (another checkpoint, another level), 5 starts with no way in and
		// the host is told it cannot. (Broken once it is in: in again as it is, it
		// keeps its orders; a game of the user's did on 2026-10-24)
		if (s_streamBroke && s_pParent->GetIVal())
		{
			CryLogAlways("[CoopAgent] the network's stream broke while it joined: quitting, the host starts its game anew");
			TerminateProcess(GetCurrentProcess(), EXIT_JOIN_BROKE);
		}
		// thrown out (the host loaded a checkpoint, its server restarted): in
		// again soon, not after the handshake's long wait; through a new relay,
		// a new address: the old one's kick comes back as the answer to the next
		// connect, "No reason", and a channel the host still holds lets none
		// through for up to 120 s (the user's game of 2026-11-01)
		static bool s_wasIn = false;
		static float s_renewAt = -1.0f;
		const bool in = pFramework->GetClientChannel() != 0;
		if (s_wasIn && !in)
		{
			CryLogAlways("[CoopAgent] out of the host's game: joining again in 5 s");
			s_nextConnect = Now() + 5.0f;
			s_renewAt = Now() + 1.0f;
		}
		s_wasIn = in;
		// joining: from the connect until the level load after it is over
		// (its player is there long before; no load within a minute: in)
		static int s_joinPhase = 0;        // 0 out or in the game, 1 connected, 2 its level loads
		static float s_connectedAt = 0.0f;
		static float s_stepAt = 0.0f;      // the channel's last step of the join
		static int s_stepCode = -1;
		static bool s_wasJoined = false;
		if (!in)
			s_joinPhase = 0;
		else if (!s_wasJoined && s_joinPhase == 0)
		{
			s_joinPhase = 1;
			s_connectedAt = s_stepAt = RealNow();
			s_stepCode = -1;
		}
		if (s_joinPhase == 1 && pFramework->GetClientChannel()->GetContextViewStateDebugCode() != s_stepCode)
		{
			s_stepCode = pFramework->GetClientChannel()->GetContextViewStateDebugCode();
			s_stepAt = RealNow();
		}
		if (s_joinPhase == 1 && CoopAI::LevelLoading())
			s_joinPhase = 2;
		// connected, and its level never begins to load: a join that stalled
		// in the network's setup (the channel up, both sides sending 44
		// packets a second, nothing more for minutes; no timeout of the
		// engine's ends it). What counts is the time since the channel's last
		// step: a slow join goes on, cut at a fixed 45 s from the connect it
		// started anew and lost all it had done (2026-11-01: steps of up to 25 s,
		// 135 s in all, 10 of 10 got in). After 90 s with no step out, a new
		// relay, in again; the third time its game quits and the host starts it
		// anew (the autotester, 2026-10-16: "the AI companion cannot join your game")
		static int s_stalls = 0;
		static ICVar* pNetLog = gEnv->pConsole->GetCVar("net_log");
		// (testing: COOP_TEST_STALL_WAIT=<seconds> in its environment: a stalled join is given that long)
		static const float s_stallWait = getenv("COOP_TEST_STALL_WAIT") ? (float)atof(getenv("COOP_TEST_STALL_WAIT")) : 90.0f;
		if (s_joinPhase == 1)
		{
			static float s_relayLogAt = 0.0f;
			if (RealNow() >= s_relayLogAt)
			{
				s_relayLogAt = RealNow() + 5.0f;
				CryLogAlways("[CoopJoin] connected %.0f s, relay: to the host %d packets %d bytes (biggest %d), back %d packets %d bytes (biggest %d)",
					RealNow() - s_connectedAt, (int)s_proxy.toHost, (int)s_proxy.bytesToHost, (int)s_proxy.bigToHost, (int)s_proxy.toGame, (int)s_proxy.bytesToGame, (int)s_proxy.bigToGame);
			}
		}
		if (s_joinPhase == 1 && !CoopAI::LevelLoading() && !pFramework->GetClientActor() && RealNow() - s_stepAt > s_stallWait)
		{
			++s_stalls;
			CryLogAlways("[CoopAgent] connected %.0f s and its level never began to load (relay %d to the host, %d back): out, a new relay, in again (%d)",
				RealNow() - s_connectedAt, (int)s_proxy.toHost, (int)s_proxy.toGame, s_stalls);
			if (pNetLog)
				pNetLog->Set(0);
			if (s_stalls >= 3)
			{
				CryLogAlways("[CoopAgent] the join stalled 3 times: quitting, the host starts it again");
				TerminateProcess(GetCurrentProcess(), EXIT_JOIN_STALLED);
			}
			s_joinPhase = 0;
			gEnv->pConsole->ExecuteString("disconnect");
			s_renewAt = Now() + 1.0f;      // (the disconnect goes out first)
			s_nextConnect = Now() + 3.0f;
			return;
		}
		if (s_renewAt >= 0.0f && Now() >= s_renewAt && !in)
		{
			s_renewAt = -1.0f;
			RenewProxy();
		}
		if (s_joinPhase == 2 || pFramework->GetClientActor())
			s_stalls = 0;
		// (testing: COOP_TEST_JOIN_STALL=1 in its environment: the first try
		// stalls, the relay lets none of the host's big packets through once
		// the channel is up)
		static const bool s_testStall = getenv("COOP_TEST_JOIN_STALL") && atoi(getenv("COOP_TEST_JOIN_STALL")) != 0;
		s_proxy.dropBig = s_testStall && s_stalls == 0 && s_joinPhase == 1 ? 1 : 0;
		// the network's own log while it connects (a stall says where)
		if (pNetLog)
		{
			const int want = s_joinPhase == 1 ? 2 : 0;
			if (pNetLog->GetIVal() != want && (want || pNetLog->GetIVal() == 2))
				pNetLog->Set(want);
		}
		if ((s_joinPhase == 2 && !CoopAI::LevelLoading()) || (s_joinPhase == 1 && pFramework->GetClientActor() && RealNow() - s_stepAt > 60.0f))
			s_joinPhase = 0;
		s_wasJoined = in && s_joinPhase == 0;
		s_joining = s_joinPhase != 0;
		UpdateBreakTimeout(s_joinPhase == 2);
		bool hostReady = true;
		if (const int parent = s_pParent->GetIVal())
		{
			hostReady = false;
			if (FILE* f = _wfopen(ReadyFile().c_str(), L"rb"))
			{
				int pid = 0;
				hostReady = fscanf(f, "%d", &pid) == 1 && pid == parent;
				fclose(f);
			}
			static bool s_waitLogged = false;
			if (!hostReady && !s_waitLogged && serviceReady)
			{
				s_waitLogged = true;
				CryLogAlways("[CoopAgent] ready, %.0f s after the start; waiting for the host's game (its level, a checkpoint)", Uptime());
			}
		}
		if (port > 0 && serviceReady && hostReady && !pFramework->GetClientChannel() && !pFramework->GetClientActor() && Now() >= s_nextConnect)
		{
			// the handshake (the key check) takes a while: a new connect would cut it
			s_nextConnect = Now() + 45.0f;
			const int local = ProxyPort(port);
			string cmd;
			cmd.Format("connect 127.0.0.1 %d", local ? local : port);
			CryLogAlways("[CoopAgent] joining the host: %s (%.0f s after the start)", cmd.c_str(), Uptime());
			gEnv->pConsole->ExecuteString(cmd.c_str());
		}
	}

	// ------------------------------------------------------------------
	// the host: the companion's game, started and ended with the setting
	PROCESS_INFORMATION s_proc = {};
	float s_notWantedSince = -1.0f, s_restartAt = 0.0f, s_startedAt = 0.0f, s_lockUntil = 0.0f;
	int s_starts = 0;
	HANDLE s_hookStop = 0;              // ends the window hook's thread
	volatile LONG s_hookMs = -1;        // when the hook was set, ms after the start (-2: never)
	bool s_hookLogged = false;

	// The engine makes its window before this DLL is loaded into that game.
	// A hook on its main thread has Windows load the DLL at the first window,
	// which is then born a tool window (no taskbar button, never active) and
	// out of sight. The thread takes a hook only once it has made its first
	// call into the window system, so a thread of its own tries until it
	// works: the host's game loop may stand still for seconds right then
	// (its level finishing to load) while the companion makes its window.
	// A hook lives as long as the thread that set it: it waits.
	struct SHookJob { DWORD thread; HANDLE process, stop; };
	DWORD WINAPI HookThread(void* p)
	{
		SHookJob* job = (SHookJob*)p;
		const DWORD start = GetTickCount();
		HHOOK hook = 0;
		while (!hook && GetTickCount() - start < 20000)
		{
			hook = CoopHookWindowsOf(job->thread);
			if (!hook && WaitForSingleObject(job->process, 1) == WAIT_OBJECT_0)
				break;
		}
		s_hookMs = hook ? (LONG)(GetTickCount() - start) : -2;
		if (hook)
		{
			HANDLE wait[2] = { job->process, job->stop };
			WaitForMultipleObjects(2, wait, FALSE, 90000);
			UnhookWindowsHookEx(hook);
		}
		CloseHandle(job->process);
		CloseHandle(job->stop);
		delete job;
		return 0;
	}

	void UnhookWindows()
	{
		if (s_hookStop)
		{
			SetEvent(s_hookStop);
			CloseHandle(s_hookStop);
			s_hookStop = 0;
		}
	}

	bool Running()
	{
		if (!s_proc.hProcess)
			return false;
		if (WaitForSingleObject(s_proc.hProcess, 0) == WAIT_OBJECT_0)
		{
			DWORD code = 0;
			const bool joinBroke = GetExitCodeProcess(s_proc.hProcess, &code) && (code == EXIT_JOIN_BROKE || code == EXIT_JOIN_STALLED);
			UnhookWindows();
			CloseHandle(s_proc.hProcess);
			CloseHandle(s_proc.hThread);
			memset(&s_proc, 0, sizeof(s_proc));
			CryLogAlways("[CoopAgent] the AI companion's game ended");
			s_restartAt = Now() + 10.0f;
			if (joinBroke && s_starts < 5)
			{
				string text;
				text.Format("AI companion could not get in: its game starts again (try %d of 5)", s_starts + 1);
				CryLogAlways("[CoopAgent] the host is told: %s", text.c_str());
				if (CHUD* pHUD = g_pGame->GetHUD())
					pHUD->DisplayTempFlashText(text.c_str(), 6.0f, ColorF(1.0f, 0.5f, 0.35f));
			}
			return false;
		}
		return true;
	}

	// CPUs the host does not use (up to 4), for the companion
	DWORD_PTR CompanionCpus()
	{
		DWORD_PTR mine = 0, all = 0;
		if (!GetProcessAffinityMask(GetCurrentProcess(), &mine, &all) || !all)
			return 0;
		DWORD_PTR others = all & ~mine;
		if (!others)
			others = all;
		DWORD_PTR mask = 0;
		int n = 0;
		for (int bit = sizeof(DWORD_PTR) * 8 - 1; bit >= 0 && n < 4; --bit)
			if (others & ((DWORD_PTR)1 << bit))
			{
				mask |= (DWORD_PTR)1 << bit;
				++n;
			}
		return mask;
	}

	// The companion's profile keeps its own game.cfg, which the game reads
	// before the command line: a new one (or one written after a fullscreen
	// start) had the game switch the whole screen to 1024x768 and back while
	// it started, and the host's taskbar jumped. It starts in a small window
	// from the first frame.
	void PrepareCompanionConfig(const std::wstring& profile)
	{
		const std::wstring path = profile + L"\\game.cfg";
		std::string kept;
		if (FILE* f = _wfopen(path.c_str(), L"rb"))
		{
			char line[1024];
			while (fgets(line, sizeof(line), f))
			{
				const char* p = line;
				while (*p == ' ' || *p == '\t')
					++p;
				if (!_strnicmp(p, "r_Fullscreen", 12) || !_strnicmp(p, "r_Width", 7) || !_strnicmp(p, "r_Height", 8)
					|| !_strnicmp(p, "s_SoundEnable", 13) || !_strnicmp(p, "s_DummySound", 12) || !_strnicmp(p, "r_Driver", 8)
					|| !_strnicmp(p, "g_startFirstTime", 16))
					continue;
				kept += line;
			}
			fclose(f);
		}
		if (!kept.empty() && kept[kept.size() - 1] != '\n')
			kept += "\n";
		// and no sound system at all: it opened the microphone as it started
		// (Windows' "microphone in use" icon came and went in the taskbar);
		// on the command line it is set too late for that
		// no renderer at all (the dedicated server's): the companion's game
		// crashed making its Direct3D device next to the host's fullscreen
		// game, and a bot needs no picture. Read before the renderer starts
		// (the command line comes after)
		kept += "r_Driver = \"NULL\"\nr_Fullscreen = 0\nr_Width = 800\nr_Height = 450\ns_SoundEnable = 0\ns_DummySound = 1\n";
		// never the first start's machine spec detection: it sets the sound
		// console variables of its spec, which in this game without a sound
		// system point into freed memory - the engine's small-block heap was
		// damaged (3 test boots of 8: the crashes in MSVCR80 as the level
		// loads, 2026-10-22; CoopSound::GuardFailedSoundSystem refuses them
		// now too); a companion its host ends never saves the flag its first
		// start sets
		kept += "g_startFirstTime = 0\n";
		if (FILE* f = _wfopen(path.c_str(), L"wb"))
		{
			fwrite(kept.data(), 1, kept.size(), f);
			fclose(f);
		}
	}

	// a companion game left over from before (its host crashed, say) holds
	// the agents' port: it goes first
	void StopLeftover()
	{
		unsigned pid = 0;
		if (FILE* f = _wfopen(PidFile().c_str(), L"rb"))
		{
			if (fscanf(f, "%u", &pid) != 1)
				pid = 0;
			fclose(f);
		}
		if (!pid || pid == GetCurrentProcessId())
			return;
		HANDLE h = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
		if (!h)
			return;
		wchar_t image[MAX_PATH] = L"";
		DWORD len = MAX_PATH;
		QueryFullProcessImageNameW(h, 0, image, &len);
		const size_t n = wcslen(image);
		if (n >= 10 && !_wcsicmp(image + n - 10, L"Crysis.exe"))
		{
			TerminateProcess(h, 0);
			WaitForSingleObject(h, 3000);
			CryLogAlways("[CoopAgent] a companion game left over from before (process %u) ended", pid);
		}
		CloseHandle(h);
	}

	// The companion's memory comes last (low memory priority), set before it
	// runs. (Its disk reads stay normal: at a very low I/O priority its level
	// took 65 s to load instead of 29.)
	void LowerCompanionPriority(HANDLE process)
	{
		typedef BOOL (WINAPI *TSetProcessInformation)(HANDLE, int, LPVOID, DWORD);
		static TSetProcessInformation pInfo = (TSetProcessInformation)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation");
		if (pInfo)
		{
			ULONG memoryPriority = 2;    // ProcessMemoryPriority (0): MEMORY_PRIORITY_LOW
			pInfo(process, 0, &memoryPriority, sizeof(memoryPriority));
		}
	}

	void StartCompanion()
	{
		const DWORD t0 = GetTickCount();
		StopLeftover();
		wchar_t exe[MAX_PATH], dll[MAX_PATH];
		GetModuleFileNameW(NULL, exe, MAX_PATH);
		GetModuleFileNameW((HMODULE)g_hInst, dll, MAX_PATH);
		// Mods\<mod>\Bin32\Coop.dll: the mod's folder name
		std::wstring modPath = dll;
		std::wstring mod = L"Coop";
		size_t bin = modPath.rfind(L'\\');
		if (bin != std::wstring::npos)
		{
			modPath.resize(bin);
			size_t folder = modPath.rfind(L'\\');
			if (folder != std::wstring::npos)
			{
				std::wstring up = modPath.substr(0, folder);
				size_t name = up.rfind(L'\\');
				mod = up.substr(name + 1);
			}
		}
		// the game's folder: Bin32\Crysis.exe
		std::wstring root = exe;
		for (int i = 0; i < 2; ++i)
		{
			size_t slash = root.rfind(L'\\');
			if (slash != std::wstring::npos)
				root.resize(slash);
		}
		// (no LOCALAPPDATA: in the game's folder)
		std::wstring base = CompanionBase();
		if (base == L"\\CrysisCoop")
			base = root + L"\\CrysisCoop";
		const std::wstring profile = base + L"\\companion";
		CreateDirectoryW(base.c_str(), 0);
		CreateDirectoryW(profile.c_str(), 0);
		PrepareCompanionConfig(profile);
		ICVar* pPort = gEnv->pConsole->GetCVar("sv_port");
		char tail[512];
		_snprintf(tail, sizeof(tail), " -coop_skipintro +coop_agent 1 +coop_agent_join %d +coop_agent_parent %u +coop_agent_port %d +coop_agent_name %s%s",
			pPort ? pPort->GetIVal() : 64087, (unsigned)GetCurrentProcessId(), s_pPort->GetIVal(), s_pName->GetString(), COMPANION_SETTINGS);
		tail[sizeof(tail) - 1] = 0;
		wchar_t wtail[512];
		MultiByteToWideChar(CP_UTF8, 0, tail, -1, wtail, 512);
		// the host's own mode (a server refuses a client whose -devmode differs)
		const bool devmode = wcsstr(GetCommandLineW(), L"-devmode") != 0;
		// the autotester (tests\autotest) sets COOP_AUTOTEST for its games:
		// their companion's log and command file are its own, the player's
		// companion.log stays as his last game left it
		wchar_t autotest[8] = L"";
		const bool isAutotest = GetEnvironmentVariableW(L"COOP_AUTOTEST", autotest, 8) > 0 && autotest[0] != L'0';
		std::wstring line = L"\"" + std::wstring(exe) + L"\" -mod " + mod + (devmode ? L" -devmode" : L"") + L" -userpath \"" + profile + L"\" -logfile "
			+ (isAutotest ? L"at_companion.log" : L"companion.log") + wtail;
		// testing: the host runs the lines of a file as console commands, the
		// companion those of its own
		ICVar* pCmdFile = gEnv->pConsole->GetCVar("coop_test_cmdfile");
		if (pCmdFile && pCmdFile->GetString()[0])
			line += isAutotest ? L" +coop_test_cmdfile at_companion_cmd.txt" : L" +coop_test_cmdfile companion_cmd.txt";
		std::vector<wchar_t> buf(line.begin(), line.end());
		buf.push_back(0);
		STARTUPINFOW si = {};
		si.cb = sizeof(si);
		si.dwFlags = STARTF_USESHOWWINDOW;
		// hidden: the engine makes and shows its window before Coop.dll is
		// there to make it a tool window, and its taskbar button came and went
		// (the taskbar's icons jumped). Coop.dll shows it, out of sight, once
		// it is one (CoopKeepTestWindowBehind; UpdateHost too)
		si.wShowWindow = SW_HIDE;
		// Crysis.exe asks for no elevation when started this way
		SetEnvironmentVariableW(L"__COMPAT_LAYER", L"RunAsInvoker");
		// while its window appears, no program may take the foreground from
		// the host's game (a new window takes it when the player has not
		// touched a key for a while; the host's fullscreen game would go)
		if (LockSetForegroundWindow(LSFW_LOCK))
			s_lockUntil = Now() + 10.0f;
		if (!CreateProcessW(exe, &buf[0], 0, 0, FALSE, CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, 0, root.c_str(), &si, &s_proc))
		{
			CryLogAlways("[CoopAgent] the AI companion's game could not be started (error %u)", (unsigned)GetLastError());
			memset(&s_proc, 0, sizeof(s_proc));
			s_restartAt = Now() + 30.0f;
			++s_starts;
			return;
		}
		if (const DWORD_PTR cpus = CompanionCpus())
			SetProcessAffinityMask(s_proc.hProcess, cpus);
		LowerCompanionPriority(s_proc.hProcess);
		UnhookWindows();
		SHookJob* job = new SHookJob();
		job->thread = s_proc.dwThreadId;
		job->stop = CreateEventW(0, TRUE, FALSE, 0);
		s_hookStop = 0;
		if (job->stop && DuplicateHandle(GetCurrentProcess(), s_proc.hProcess, GetCurrentProcess(), &job->process, SYNCHRONIZE, FALSE, 0)
			&& DuplicateHandle(GetCurrentProcess(), job->stop, GetCurrentProcess(), &s_hookStop, 0, FALSE, DUPLICATE_SAME_ACCESS))
		{
			s_hookMs = -1;
			s_hookLogged = false;
			ResumeThread(s_proc.hThread);
			CloseHandle(CreateThread(0, 0, HookThread, job, 0, 0));
		}
		else
		{
			if (job->stop)
				CloseHandle(job->stop);
			delete job;
			ResumeThread(s_proc.hThread);
		}
		++s_starts;
		s_startedAt = Now();
		CryLogAlways("[CoopAgent] AI companion started (process %u, joins 127.0.0.1:%d, agents on 127.0.0.1:%d) in %u ms",
			(unsigned)s_proc.dwProcessId, pPort ? pPort->GetIVal() : 64087, s_pPort->GetIVal(), (unsigned)(GetTickCount() - t0));
	}

	void StopCompanion(const char* why)
	{
		if (!Running())
			return;
		CryLogAlways("[CoopAgent] AI companion stopped (%s)", why);
		TerminateProcess(s_proc.hProcess, 0);
		WaitForSingleObject(s_proc.hProcess, 3000);
		UnhookWindows();
		CloseHandle(s_proc.hProcess);
		CloseHandle(s_proc.hThread);
		memset(&s_proc, 0, sizeof(s_proc));
	}

	// the host's game is in the level for good: no checkpoint being loaded
	// (Continue), no cutscene playing, its player there for a few seconds.
	// (A join during the fullscreen intro crashed the host's game in the
	// engine's file streaming, CCachedFileData::GetData; and the companion
	// would only stand there anyway.) And nothing broke for a while: the
	// host's game keeps every break for the games that join, each when its
	// record ends (120 frames, ~4 s), and a game that joins while that list
	// still grows gets its entities only after it made every break again,
	// one a frame at its one frame a second (the user's save of 2026-10-14
	// with coop_load_ids 1: a palm tree on a house, the house fell in after
	// the load for 30 s; the companion joined 150 s after the load, or never
	// when a break it could not make held it for 140 frames). While things
	// keep breaking (a fight) it waits at most 30 s
	const float BREAK_QUIET_SECONDS = 6.0f;
	const float BREAK_QUIET_WAIT_MAX = 30.0f;

	bool HostWorldReady()
	{
		static float s_since = -1.0f;
		static bool s_ready = false;
		CHUD* pHUD = g_pGame->GetHUD();
		const bool now = !CoopSave::IsBusy() && g_pGame->GetIGameFramework()->GetClientActor() != 0
			&& g_pGame->GetIGameFramework()->GetClientActor()->GetHealth() > 0
			&& !(pHUD && pHUD->IsCutscenePlaying());
		if (!now)
		{
			s_since = -1.0f;
			s_ready = false;
			return false;
		}
		if (s_ready)
			return true;
		if (s_since < 0.0f)
			s_since = Now();
		const float settled = Now() - s_since;
		if (settled <= 3.0f)
			return false;
		const float sinceBreak = CoopAI::SecondsSinceBreak();
		if (sinceBreak < BREAK_QUIET_SECONDS && settled < 3.0f + BREAK_QUIET_WAIT_MAX)
			return false;
		s_ready = true;
		if (settled > 3.5f)
			CryLogAlways("[CoopAgent] the host's game is ready %.0f s after its player is there (%s)", settled,
				sinceBreak >= BREAK_QUIET_SECONDS ? "things stopped breaking" : "things still break: it waited long enough");
		return true;
	}

	float s_readySince = -1.0f;    // when the host's game became ready (-1: not ready)
	float s_joinableSince = -1.0f; // ... after its last load or level change: a checkpoint saved, a death, a scene keep nobody out
	bool s_worldChanged = true;    // a load or a level change since
	float s_lastInGame = -1.0f;    // when the companion's player was last seen in the host's game
	int s_failureTold = 0;         // the state whose message TellFailure has given (0: none)

	void SetHostReady(bool ready)
	{
		static int s_written = -1;
		if ((int)ready == s_written)
			return;
		s_written = ready;
		static float s_notReadySince = -1.0f;
		s_readySince = ready ? Now() : -1.0f;
		if (ready)
		{
			// (a game not in yet cannot connect meanwhile: that time does not
			// count, and the clock goes on from where it was, see CompanionSeconds)
			if (s_notReadySince >= 0.0f)
			{
				const float paused = Now() - s_notReadySince;
				s_joinableSince = std::min(s_joinableSince + paused, Now());
				s_startedAt = std::min(s_startedAt + paused, Now());
				s_lastInGame = std::min(s_lastInGame + paused, Now());
				s_lastJoinStep = std::min(s_lastJoinStep + paused, Now());
			}
			if (s_worldChanged)
				s_joinableSince = Now();
			s_worldChanged = false;
			if (FILE* f = _wfopen(ReadyFile().c_str(), L"wb"))
			{
				fprintf(f, "%u", (unsigned)GetCurrentProcessId());
				fclose(f);
			}
		}
		else
		{
			s_notReadySince = Now();
			DeleteFileW(ReadyFile().c_str());
		}
	}

	// the host is told on the screen when the companion cannot join (not
	// only in the co-op menu), once per failure; the 5 starts used up are told
	// even after a start's own "cannot join"
	void TellFailure()
	{
		static float s_nextCheck = 0.0f;
		if (Now() < s_nextCheck)
			return;
		s_nextCheck = Now() + 1.0f;
		const int state = CoopAgent::CompanionState();
		const bool failed = state == 3 || (state == 1 && CoopAgent::CompanionSeconds() >= CoopAgent::JOIN_TIMEOUT);
		if (!failed)
		{
			if (state == 2)
				s_failureTold = 0;
			return;
		}
		if (s_failureTold == state)
			return;
		// (a scene that hides the HUD: not drawn, told when it is over)
		CHUD* pHUD = g_pGame->GetHUD();
		if (pHUD && pHUD->IsInCinematic())
			return;
		s_failureTold = state;
		const char* text = state == 3
			? "AI companion cannot join: its game started 5 times and did not get in. Esc > Co-op game: turn it off and on"
			: "AI companion cannot join your game. Esc > Co-op game: turn it off and on";
		CryLogAlways("[CoopAgent] told the host: %s", text);
		if (pHUD)
			pHUD->DisplayTempFlashText(text, 10.0f, ColorF(1.0f, 0.5f, 0.35f));
	}

	void UpdatePendingEnters();

	void SendVehicleDamage();
	void RestoreCrew();

	void UpdateHost()
	{
		if (gEnv->bServer)
			UpdatePendingEnters();
		// The companion's window is made a tool window out of sight inside its
		// own game (the window hook, GameDll.cpp). Not from here: styling or
		// moving another process's window waits for that process's thread,
		// and the host's game stood still 2 s while the companion loaded.
		if (!s_hookLogged && s_hookMs != -1)
		{
			s_hookLogged = true;
			if (s_hookMs >= 0)
				CryLogAlways("[CoopAgent] window hook on the companion's game %d ms after its start", (int)s_hookMs);
			else
				CryLogAlways("[CoopAgent] no window hook on the companion's game: its window may show for a moment");
		}
		if (s_lockUntil > 0.0f && Now() > s_lockUntil)
		{
			LockSetForegroundWindow(LSFW_UNLOCK);
			s_lockUntil = 0.0f;
		}
		const bool hosting = gEnv->bServer && gEnv->bMultiplayer && CoopAI::IsCoopSession();
		const bool want = s_pCompanion->GetIVal() != 0 && hosting;
		if (hosting)
		{
			SendVehicleDamage();
			RestoreCrew();
		}
		SetHostReady(want && HostWorldReady());
		if (want)
		{
			s_notWantedSince = -1.0f;
			// not before the host's world is ready: a checkpoint loaded by
			// Continue restarts the host's server, and a companion that had
			// just joined was thrown out
			if (!Running() && Now() >= s_restartAt && s_starts < 5)
				StartCompanion();
			TellFailure();
			return;
		}
		if (!Running())
		{
			if (!s_pCompanion->GetIVal())
			{
				s_starts = 0;
				s_failureTold = 0;
			}
			return;
		}
		// turned off: at once; not hosting: after a while (a level change)
		if (!s_pCompanion->GetIVal())
			StopCompanion("turned off in the co-op menu");
		else if (s_notWantedSince < 0)
			s_notWantedSince = Now();
		else if (Now() - s_notWantedSince > 30.0f)
			StopCompanion("the host is not in a co-op game");
	}

	// ------------------------------------------------------------------
	// the server side of a companion's requests
	// the AI navigation's way from one point to another, as the soldiers
	// find theirs: A* over its graph (the outdoor triangles, the indoor
	// waypoints), then straightened where a straight walk is valid
	// a link of the outdoor navigation up a slope too steep for a player's body
	// (the terrain's, TerrainWalkable: the soldiers' navigation leaves slope out).
	// Under the rock below Tank's AA gun the host's way went straight up a face of
	// 45-68 degrees; the companion pressed against it for a minute and never got
	// to the host lying up there, the user's game of 2026-11-02. Looked at once a
	// link a level
	// up from p to q too steep for the body: a rise of 1.5 m over 1.5 m (45
	// degrees, where it slides) anywhere on the terrain between, unless a floor
	// stands over it there (stairs, a deck, a bridge: a static hit facing up)
	bool SlopeTooSteep(const Vec3& p, const Vec3& q)
	{
		I3DEngine* p3D = gEnv->p3DEngine;
		if (!p3D || q.z - p.z < 1.0f)
			return false;
		Vec3 dir = q - p;
		dir.z = 0.0f;
		const float len = dir.GetLength();
		if (len < 1.5f)
			return false;
		dir /= len;
		const int back = 3;
		float zs[128];
		const int steps = std::min(127, (int)(len / 0.5f));
		zs[0] = p3D->GetTerrainElevation(p.x, p.y);
		const float top = std::max(p.z, q.z) + 2.5f;
		for (int k = 1; k <= steps; ++k)
		{
			const Vec3 at = p + dir * (0.5f * (float)k);
			zs[k] = p3D->GetTerrainElevation(at.x, at.y);
			if (k >= back && zs[k] - zs[k - back] > 1.5f)
			{
				ray_hit hit;
				if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(at.x, at.y, top), Vec3(0, 0, zs[k] + 0.1f - top), ent_static, WALK_GEOM, &hit, 1) || hit.n.z < 0.7f)
					return true;
			}
		}
		return false;
	}

	bool SteepLink(IGraph* pGraph, unsigned link, const Vec3& p, const Vec3& q)
	{
		static std::map<unsigned, bool> s_links;
		static IGraph* s_graph = 0;
		static string s_level;
		const char* level = g_pGame ? g_pGame->GetIGameFramework()->GetLevelName() : 0;
		if (s_graph != pGraph || s_level != (level ? level : ""))
		{
			s_links.clear();
			s_graph = pGraph;
			s_level = level ? level : "";
		}
		std::map<unsigned, bool>::const_iterator it = s_links.find(link);
		if (it != s_links.end())
			return it->second;
		const bool steep = SlopeTooSteep(p, q);
		s_links[link] = steep;
		return steep;
	}

	int s_steepLeftOut = 0;     // the last FindPath: links up a slope left out (-1: none, only up a slope)

	bool FindPath(const Vec3& from, const Vec3& to, std::vector<Vec3>& out)
	{
		out.clear();
		s_steepLeftOut = 0;
		IAISystem* pAI = gEnv->pAISystem;
		IGraph* pGraph = pAI ? pAI->GetNodeGraph() : 0;
		if (!pGraph)
			return false;
		const IAISystem::tNavCapMask mask = IAISystem::NAV_TRIANGULAR | IAISystem::NAV_WAYPOINT_HUMAN | IAISystem::NAV_ROAD;
		const float radius = 0.4f;
		const unsigned a = pGraph->GetEnclosing(from, mask, radius, 0, 0.0f, 0, true, "coop companion");
		const unsigned b = pGraph->GetEnclosing(to, mask, radius, 0, 0.0f, 0, true, "coop companion");
		GraphNode* pStart = a ? pGraph->GetNode(a) : 0;
		GraphNode* pGoal = b ? pGraph->GetNode(b) : 0;
		if (!pStart || !pGoal)
			return false;
		struct SOpen
		{
			float f;
			GraphNode* pNode;
			bool operator<(const SOpen& o) const { return f > o.f; }
		};
		struct SSeen
		{
			float g;
			GraphNode* pFrom;
			bool closed;
		};
		std::priority_queue<SOpen> open;
		std::map<GraphNode*, SSeen> seen;
		const Vec3 goalPos = pGraph->GetNodePos(pGoal);
		bool found = false;
		// (first without the links up a slope too steep to walk; none then: with
		// them, as the soldiers go - a strength jump, a climb may get it up)
		int steep = 0;
		// (a search without the slopes that found nothing: not again for that pair for a while)
		static std::map<std::pair<unsigned, unsigned>, float> s_slopeNone;
		const std::pair<unsigned, unsigned> pair(a, b);
		std::map<std::pair<unsigned, unsigned>, float>::const_iterator none = s_slopeNone.find(pair);
		const bool skipSlope = none != s_slopeNone.end() && gEnv->pTimer->GetCurrTime() - none->second < 10.0f && gEnv->pTimer->GetCurrTime() >= none->second;
		bool cutOff = false;
		for (int pass = OldMove() || skipSlope ? 1 : 0; pass < 2 && !found; ++pass)
		{
			while (!open.empty())
				open.pop();
			seen.clear();
			const SSeen s0 = { 0.0f, 0, false };
			seen[pStart] = s0;
			const SOpen o0 = { pGraph->GetNodePos(pStart).GetDistance(goalPos), pStart };
			open.push(o0);
			// (the slope's search shorter: one that finds nothing is a host's hitch each ask)
			int n = 0;
			for (; !open.empty() && n < (pass ? 40000 : 8000); ++n)
			{
				const SOpen cur = open.top();
				open.pop();
				SSeen& sc = seen[cur.pNode];
				if (sc.closed)
					continue;
				sc.closed = true;
				if (cur.pNode == pGoal)
				{
					found = true;
					break;
				}
				const Vec3 p = pGraph->GetNodePos(cur.pNode);
				const bool outdoor = (pGraph->GetNavType(cur.pNode) & IAISystem::NAV_TRIANGULAR) != 0;
				const unsigned links = pGraph->GetNumNodeLinks(cur.pNode);
				for (unsigned i = 0; i < links; ++i)
				{
					const unsigned link = pGraph->GetGraphLink(cur.pNode, i);
					if (pGraph->GetRadiusFromLink(link) < radius)
						continue;
					GraphNode* pNext = pGraph->GetNextNode(link);
					if (!pNext || !(pGraph->GetNavType(pNext) & mask))
						continue;
					const Vec3 q = pGraph->GetNodePos(pNext);
					if (!pass && outdoor && (pGraph->GetNavType(pNext) & IAISystem::NAV_TRIANGULAR) && q.z - p.z >= 1.0f && SteepLink(pGraph, link, p, q))
					{
						++steep;
						continue;
					}
					const float g = sc.g + p.GetDistance(q);
					std::map<GraphNode*, SSeen>::iterator it = seen.find(pNext);
					if (it != seen.end() && (it->second.closed || it->second.g <= g))
						continue;
					const SSeen sn = { g, cur.pNode, false };
					seen[pNext] = sn;
					const SOpen on = { g + q.GetDistance(goalPos), pNext };
					open.push(on);
				}
			}
			if (!pass && !found)
			{
				cutOff = n >= 8000;
				s_slopeNone[pair] = gEnv->pTimer->GetCurrTime();
				if (s_slopeNone.size() > 200)
					s_slopeNone.clear();
			}
			s_steepLeftOut = found ? (pass && !OldMove() ? (cutOff ? -2 : -1) : steep) : 0;
		}
		if (!found)
			return false;
		std::vector<Vec3> nodes;
		for (GraphNode* pNode = pGoal; pNode; pNode = seen[pNode].pFrom)
			nodes.push_back(pGraph->GetNodePos(pNode));
		std::reverse(nodes.begin(), nodes.end());
		nodes.push_back(to);
		// straightened: from each point to the farthest one in a straight walk
		Vec3 at = from;
		int sweeps = 40;
		for (size_t i = 0; i < nodes.size(); )
		{
			size_t reach = i;
			for (size_t j = std::min(nodes.size() - 1, i + 12); j > i; --j)
			{
				Vec3 end = nodes[j];
				IAISystem::ENavigationType type = IAISystem::NAV_UNSET;
				// the navigation leaves out fence posts, bins, rocks a little
				// off its edges: the body is swept along too (a few times a
				// way: they are not cheap)
				if (pAI->IsSegmentValid(mask, radius, at, end, type) && (OldMove() || !SlopeTooSteep(at, end)) && (sweeps <= 0 || (--sweeps, ClearWay(0, at, end))))
				{
					reach = j;
					break;
				}
			}
			// (the start triangle's middle up a slope from where it stands: not a point of it)
			if (reach == 0 && i == 0 && !OldMove() && SlopeTooSteep(from, nodes[0]) && nodes.size() > 1)
			{
				i = 1;
				continue;
			}
			out.push_back(nodes[reach]);
			at = nodes[reach];
			i = reach + 1;
		}
		return !out.empty();
	}

	// solid between two points (leaves and grass are not; for a cover nor
	// what rounds fly through: a railing hid it from nobody's rounds)
	bool SolidBetween(const Vec3& a, const Vec3& b, IPhysicalEntity** pSkip, int nSkip, int mode = eT_Fire)
	{
		ray_hit hit;
		return FirstBlock(a, b - a, ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid, pSkip, nSkip, hit, mode);
	}

	// how it fights from a place: 0 standing up, 1 leaning out to the left,
	// 2 to the right (facing the threat) sees the point; 3 not at all
	int PeekFrom(const Vec3& p, const Vec3& at, IPhysicalEntity** pSkip, int nSkip)
	{
		// (the gun's height: the eyes over the top and the gun below it was
		// no shot, all into the cover)
		// (its eyes and its rounds both: a railing the rounds pass, a grate its
		// eyes see through, the review)
		auto clearLine = [&](const Vec3& from) { return !SolidBetween(from, at, pSkip, nSkip, eT_See) && !SolidBetween(from, at, pSkip, nSkip, eT_Shoot); };
		if (clearLine(p + Vec3(0, 0, 1.4f)))
			return 0;
		Vec3 to = at - p;
		to.z = 0;
		to.NormalizeSafe(Vec3(0, 1, 0));
		const Vec3 left(-to.y, to.x, 0);
		if (clearLine(p + Vec3(0, 0, 1.35f) + left * 0.4f))
			return 1;
		if (clearLine(p + Vec3(0, 0, 1.35f) - left * 0.4f))
			return 2;
		return 3;
	}

	// cover from a threat: of the places around the agent (up to 20 m),
	// the nearest one the threat can not see a crouching head at, not
	// toward the threat, and reachable (the AI navigation's way)
	// the server: an AI that is after the agent (alive, in the world, hostile to it)
	bool HostileTo(IActor* pActor, IActor* pAgent)
	{
		if (!pActor || pActor->IsPlayer() || pActor->GetHealth() <= 0 || pActor->GetEntity()->IsHidden())
			return false;
		IAIObject* pAI = pActor->GetEntity()->GetAI();
		IAIObject* pTarget = pAgent->GetEntity()->GetAI();
		return pAI && pTarget && pAI->IsHostile(pTarget, false);
	}

	// cover from the danger: of the places around the agent (up to 30 m),
	// one that the nearest enemies (the one it fights first) can not see a
	// crouching head at, not toward them, not away from the host, and that
	// it can walk to (the AI navigation's way)
	// (the first hard of named must not see the place; tetherRadius > 0: none
	// farther from tether; prone: the place hides it only lying down)
	// (coop_test_cover's "old": the places as they were before 2026-10-26 - no
	// test that a body fits there, none along parked vehicles, the AI
	// navigation's way past a vehicle)
	bool s_coverOldRules = false;

	bool FindCover(IActor* pAgent, const std::vector<IActor*>& named, int hard, const Vec3& tether, float tetherRadius,
		const std::vector<Vec3>& avoid, std::vector<Vec3>& path, Vec3& cover, int& peek, bool& prone, const Vec3* pFrom = 0)
	{
		Vec3 from = pFrom ? *pFrom : pAgent->GetEntity()->GetWorldPos();
		prone = false;
		// (its feet on the ground below it: put back 6 m up after "falling
		// through the ground", every place round it was too far down and the
		// answer was "none found", the user's game of 2026-10-21)
		{
			// (only when it is in the air: on a crate, a deck or a boat its feet
			// are where it stands, the review)
			IPhysicalEntity* pSelf = pAgent->GetEntity()->GetPhysics();
			ray_hit floor;
			if (gEnv->pPhysicalWorld->RayWorldIntersection(from + Vec3(0, 0, 0.5f), Vec3(0, 0, -12.0f), ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
				rwi_stop_at_pierceable | rwi_colltype_any, &floor, 1, &pSelf, pSelf ? 1 : 0) && from.z - floor.pt.z > 1.5f)
				from.z = floor.pt.z;
		}
		// the threats: those named (who shot it first), every soldier after
		// it (its attention on it: it hid from the one it aimed at while
		// others shot it, 11 of 18 times in the user's games), the nearest
		// others: up to 8 in all
		std::vector<IActor*> threats(named.begin(), named.end());
		std::vector<std::pair<float, IActor*> > others;
		IAIObject* pAgentAI = pAgent->GetEntity()->GetAI();
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
			if (std::find(threats.begin(), threats.end(), pActor) == threats.end() && HostileTo(pActor, pAgent))
			{
				const float d = pActor->GetEntity()->GetWorldPos().GetDistance(from);
				IAIObject* pAI = pActor->GetEntity()->GetAI();
				IPipeUser* pPipe = pAI ? pAI->CastToIPipeUser() : 0;
				const bool after = pPipe && pAgentAI && pPipe->GetAttentionTarget() == pAgentAI;
				if (d < 60.0f || (after && d < 120.0f))
					others.push_back(std::make_pair(after ? d - 1000.0f : d, pActor));
			}
		std::sort(others.begin(), others.end());
		for (size_t i = 0; i < others.size() && threats.size() < 8; ++i)
			threats.push_back(others[i].second);
		std::vector<Vec3> eyes, feet;
		std::vector<IPhysicalEntity*> rides;   // a threat's own vehicle (a truck's gunner: its truck is no wall between)
		for (size_t i = 0; i < threats.size(); ++i)
		{
			eyes.push_back(EyePos(threats[i]));
			feet.push_back(threats[i]->GetEntity()->GetWorldPos());
			IVehicle* pRide = threats[i]->GetLinkedVehicle();
			rides.push_back(pRide ? pRide->GetEntity()->GetPhysics() : 0);
		}
		// burning wrecks to be: no cover next to a vehicle shot to pieces
		// (it hid by a car the soldiers were shooting and died in its
		// explosion, the user's game of 2026-10-17)
		std::vector<Vec3> wrecks;
		IVehicleIteratorPtr pVehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pVehicle = pVehicles->Next())
			if (!pVehicle->IsDestroyed() && Wear(pVehicle) > 0.5f && pVehicle->GetEntity()->GetWorldPos().GetDistance(from) < 45.0f)
				wrecks.push_back(pVehicle->GetEntity()->GetWorldPos());
		IActor* pHost = g_pGame->GetIGameFramework()->GetClientActor();
		const Vec3 host = pHost ? pHost->GetEntity()->GetWorldPos() : from;
		IPhysicalEntity* skip[2];
		int nSkip = 0;
		if (IPhysicalEntity* p = pAgent->GetEntity()->GetPhysics())
			skip[nSkip++] = p;
		struct SCandidate
		{
			float score;
			Vec3 pos;
			int peek;
			bool lying;     // hidden there only lying down
			bool operator<(const SCandidate& o) const { return score < o.score; }
		};
		std::vector<SCandidate> candidates;
		// (where it stands first, then 2 m round it: the nearest cover is the
		// best, every fall back was a run of 4 m and more under fire)
		static const float s_radii[] = { 0.0f, 2.0f, 4.0f, 7.0f, 11.0f, 15.0f, 20.0f, 25.0f, 30.0f };
		hard = max(1, min(hard, (int)eyes.size()));
		// (what a body stands in the way of there: the level, vehicles and
		// other heavy things; not itself, loose light things, bodies lying)
		std::vector<IPhysicalEntity*> bodySkip(skip, skip + nSkip);
		{
			IPhysicalEntity** list = 0;
			const int count = gEnv->pPhysicalWorld->GetEntitiesInBox(from - Vec3(33.0f, 33.0f, 5.0f), from + Vec3(33.0f, 33.0f, 5.0f), list, ent_rigid | ent_sleeping_rigid);
			for (int i = 0; i < count; ++i)
				if (!Heavy(list[i]) || list[i]->GetType() == PE_ARTICULATED)
					bodySkip.push_back(list[i]);
		}
		// one place looked at (its ground found)
		auto consider = [&](const Vec3& p, float radius)
		{
			// (held to a downed teammate: none farther from him)
			if (tetherRadius > 0.0f && Dist2D(p, tether) > tetherRadius)
				return;
			// (a cover it gave up a moment ago: not again, nor 2 m round it -
			// the first ring, behind the same railing; where it stands only when
			// it is still in that cover)
			for (size_t b = 0; b < avoid.size(); ++b)
				if (Dist2D(p, avoid[b]) < (radius > 0.0f ? 2.0f : 1.0f) && fabsf(p.z - avoid[b].z) < 2.0f)
					return;
			// not next to any of them (it fell back from 13 m to 1 m of a
			// shotgunner), nor next to a wreck to be
			bool close = false;
			for (size_t e = 0; e < feet.size() && !close; ++e)
				close = Dist2D(p, feet[e]) < 8.0f;
			for (size_t w = 0; w < wrecks.size() && !close; ++w)
				close = Dist2D(p, wrecks[w]) < 8.0f;
			if (close)
				return;
			// a body fits there: no place inside a parked vehicle (the ground
			// under it is no place to stand, and from inside it every ray ends
			// in its body - "hidden" from everybody. At the gate it was given
			// the middle of the LTV it had just left, could not get in there
			// and went to and fro at its side, the user's game of 2026-10-26),
			// nor inside a wall or a rock
			for (int b = 0; b < 2 && !s_coverOldRules; ++b)
			{
				primitives::sphere ball;
				ball.center = p + Vec3(0, 0, b ? 1.15f : 0.65f);
				ball.r = 0.28f;
				if (gEnv->pPhysicalWorld->PrimitiveWorldIntersection(ball.type, &ball, Vec3(ZERO), ent_static | ent_rigid | ent_sleeping_rigid, 0, 0,
					WALK_GEOM, 0, 0, 0, bodySkip.empty() ? 0 : &bodySkip[0], (int)bodySkip.size()) > 0.0f)
					return;
			}
			// hidden: solid between each of their eyes and a crouching
			// head there. Those who hit it a moment ago (the first hard
			// named) must all be hidden from, the others count; seen by
			// one of those, no more rays for this spot. Not hidden so:
			// lying down (a head 0.4 m up), a second choice
			int seenBy = 0;
			bool hardSees = false;
			for (size_t e = 0; e < eyes.size() && !hardSees; ++e)
			{
				IPhysicalEntity* skipE[2];
				int nE = 0;
				if (nSkip)
					skipE[nE++] = skip[0];
				if (rides[e])
					skipE[nE++] = rides[e];
				// (those who hit it: its chest too - a rail at the head's
				// height is no cover between the bars, the review)
				if (!SolidBetween(eyes[e], p + Vec3(0, 0, 1.0f), skipE, nE) || ((int)e < hard && !SolidBetween(eyes[e], p + Vec3(0, 0, 0.6f), skipE, nE)))
				{
					hardSees = (int)e < hard;
					++seenBy;
				}
			}
			bool lying = false;
			if (hardSees)
			{
				for (int e = 0; e < hard && !lying; ++e)
				{
					IPhysicalEntity* skipE[2];
					int nE = 0;
					if (nSkip)
						skipE[nE++] = skip[0];
					if (rides[e])
						skipE[nE++] = rides[e];
					if (!SolidBetween(eyes[e], p + Vec3(0, 0, 0.4f), skipE, nE))
						lying = true;    // (seen lying down too: no use)
				}
				if (lying)
					return;
				lying = true;
			}
			// (nearer to those who shot it costs; the others, soldiers that
			// never fired among them, are not to step away from: each new
			// ask went farther off, 4 m at a time, the user's game)
			float closer = 0.0f;
			for (int e = 0; e < hard; ++e)
				closer += max(0.0f, Dist2D(from, eyes[e]) - Dist2D(p, eyes[e]));
			// (where it fights from there: looked at below, for the best few)
			const SCandidate c = { radius + closer * 2.0f + seenBy * 6.0f + max(0.0f, Dist2D(p, host) - 20.0f) * 0.5f + (lying ? 4.0f : 0.0f), p, -1, lying };
			candidates.push_back(c);
		};
		// the ground at a place on the map near its height (not on a roof, not
		// down a cliff); false: none
		auto groundAt = [&](Vec3& p) -> bool
		{
			ray_hit hit;
			if (!gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(p.x, p.y, from.z + 3.0f), Vec3(0, 0, -8.0f),
				ent_static | ent_terrain, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, skip, nSkip))
				return false;
			p = hit.pt;
			return fabsf(p.z - from.z) <= 3.0f;
		};
		for (int r = 0; r < 9; ++r)
			for (int k = 0; k < (r == 0 ? 1 : r == 1 ? 12 : 24); ++k)
			{
				const float a = k * gf_PI2 / (r == 1 ? 12.0f : 24.0f);
				Vec3 p = from + Vec3(cosf(a), sinf(a), 0) * s_radii[r];
				if (groundAt(p))
					consider(p, s_radii[r]);
			}
		// close along a vehicle parked near, all round it (the far side from
		// them among those places): the rings' places fell inside it or a few
		// metres off it, it was given its middle (the review of the user's
		// game of 2026-10-26: "if it has to hide, go behind the car"). Not a
		// vehicle shot half to pieces (the wrecks above), one that moves, one
		// of theirs or one somebody sits in
		{
			IVehicleIteratorPtr pCars = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
			while (IVehicle* pCar = s_coverOldRules ? 0 : pCars->Next())
			{
				IEntity* pCarEntity = pCar->GetEntity();
				IVehicleMovement* pMovement = pCar->GetMovement();
				// (not one shot at much: the soldiers shoot it on, and only the
				// host's game knows its damage; none while it fights for a downed
				// teammate - the camp's jeep blew up by the body, the review)
				if (tetherRadius > 0.0f || pCar->IsDestroyed() || Wear(pCar) > 0.1f || pCarEntity->IsHidden() || Dist2D(pCarEntity->GetWorldPos(), from) > 15.0f
					|| fabsf(pCarEntity->GetWorldPos().z - from.z) > 3.0f || !pMovement || pMovement->GetMovementType() != IVehicleMovement::eVMT_Land
					|| !StandsStill(pCar) || HasPlayer(pCar))
					continue;
				// (a crew after it: their vehicle; the server's AI itself, not the
				// mirror CrewHostile reads in the companion's game)
				bool theirs = false;
				for (unsigned int s = 1; s <= pCar->GetSeatCount() && !theirs; ++s)
					if (IVehicleSeat* pSeat = pCar->GetSeatById((TVehicleSeatId)s))
						theirs = HostileTo(ActorOf(pSeat->GetPassenger()), pAgent);
				for (size_t e = 0; e < rides.size() && !theirs; ++e)
					theirs = rides[e] && rides[e] == pCarEntity->GetPhysics();
				if (theirs)
					continue;
				AABB box;
				pCarEntity->GetLocalBounds(box);
				const Matrix34& tm = pCarEntity->GetWorldTM();
				Vec3 ax = tm.GetColumn0(), ay = tm.GetColumn1();
				const float sx = Vec3(ax.x, ax.y, 0).GetLength(), sy = Vec3(ay.x, ay.y, 0).GetLength();
				ax.z = 0.0f;
				ay.z = 0.0f;
				ax.NormalizeSafe(Vec3(1, 0, 0));
				ay.NormalizeSafe(Vec3(0, 1, 0));
				const Vec3 mid = tm * box.GetCenter();
				const float hx = (box.max.x - box.min.x) * 0.5f * sx, hy = (box.max.y - box.min.y) * 0.5f * sy;
				// (0.9 m off its sides every metre or so, and its corners)
				for (int side = 0; side < 4; ++side)
				{
					const Vec3 out = side == 0 ? ax : side == 1 ? -ax : side == 2 ? ay : -ay;
					const Vec3 along = side < 2 ? ay : ax;
					const float half = side < 2 ? hy : hx;
					const float off = (side < 2 ? hx : hy) + 0.9f;
					const int n = max(1, (int)(half * 2.0f / 1.2f));
					for (int i = 0; i <= n; ++i)
					{
						Vec3 q = mid + out * off + along * (-half + 2.0f * half * (float)i / (float)n);
						if (groundAt(q))
							consider(q, Dist2D(from, q));
					}
				}
				for (int c = 0; c < 4; ++c)
				{
					Vec3 q = mid + ax * ((c & 1) ? hx + 0.65f : -hx - 0.65f) + ay * ((c & 2) ? hy + 0.65f : -hy - 0.65f);
					if (groundAt(q))
						consider(q, Dist2D(from, q));
				}
			}
		}
		// (no hidden place close by: none. It was the place farthest from them
		// 22 m off; the companion lies down where it is now and shoots back)
		std::sort(candidates.begin(), candidates.end());
		// a place to fight from: standing up, or leaning out to a side, it
		// sees the first threat's chest (a blind peek is no shot), for the
		// 12 best only (3 rays each)
		if (!threats.empty())
		{
			IPhysicalEntity* skip0[2];
			int n0 = 0;
			if (nSkip)
				skip0[n0++] = skip[0];
			if (rides[0])
				skip0[n0++] = rides[0];
			for (size_t i = 0; i < candidates.size() && i < 12; ++i)
				if (candidates[i].peek < 0)
				{
					candidates[i].peek = PeekFrom(candidates[i].pos, eyes[0] - Vec3(0, 0, 0.3f), skip0, n0);
					if (candidates[i].peek == 3)
						candidates[i].score += 6.0f;
				}
			std::sort(candidates.begin(), candidates.begin() + min(candidates.size(), (size_t)12));
		}
		for (size_t i = 0; i < candidates.size() && i < 8; ++i)
		{
			if (candidates[i].peek < 0)
				candidates[i].peek = 3;
			// (where it stands, or a step off with nothing between and level:
			// no way to ask for. Behind a wall 2 m off is not a step, the review)
			const Vec3 c = candidates[i].pos;
			IPhysicalEntity* pSelfPhys = pAgent->GetEntity()->GetPhysics();
			if (Dist2D(from, c) < 0.5f
				|| (Dist2D(from, c) < 2.5f && fabsf(c.z - from.z) < 0.5f
					&& !SolidBetween(from + Vec3(0, 0, 0.5f), c + Vec3(0, 0, 0.5f), &pSelfPhys, pSelfPhys ? 1 : 0, eT_Walk)
					&& !SolidBetween(from + Vec3(0, 0, 1.2f), c + Vec3(0, 0, 1.2f), &pSelfPhys, pSelfPhys ? 1 : 0, eT_Walk)))
			{
				path.clear();
				path.push_back(candidates[i].pos);
				cover = candidates[i].pos;
				peek = candidates[i].peek;
				prone = candidates[i].lying;
				return true;
			}
			// (only a vehicle between, close: the cover itself as the way, its
			// own squares go round the car. The AI navigation knows no
			// vehicles: its way was a point 3-5 m back, MoveTo went there first
			// - out into the open, shot - and back to the car's side, again and
			// again; the user's game of 2026-10-26)
			if (!s_coverOldRules && Dist2D(from, c) < 12.0f && pSelfPhys && !ClearWay(static_cast<CPlayer*>(pAgent), from, c) && ClearWay(static_cast<CPlayer*>(pAgent), from, c, 0.3f, false))
			{
				path.clear();
				path.push_back(c);
				cover = c;
				peek = candidates[i].peek;
				prone = candidates[i].lying;
				return true;
			}
			if (!FindPath(from, candidates[i].pos, path))
				continue;
			// the way there not much longer than the straight line
			float length = 0.0f;
			Vec3 at = from;
			for (size_t j = 0; j < path.size(); ++j)
			{
				length += Dist2D(at, path[j]);
				at = path[j];
			}
			if (length < Dist2D(from, candidates[i].pos) * 2.0f + 6.0f)
			{
				cover = candidates[i].pos;
				peek = candidates[i].peek;
				prone = candidates[i].lying;
				return true;
			}
		}
		path.clear();
		return false;
	}

	void CmdTestAmmo(IConsoleCmdArgs* pArgs)
	{
		IActor* pActor = pArgs->GetArgCount() > 3 && gEnv->bServer ? ActorByName(pArgs->GetArg(1)) : 0;
		IEntityClass* pAmmo = pActor ? gEnv->pEntitySystem->GetClassRegistry()->FindClass(pArgs->GetArg(2)) : 0;
		if (!pAmmo || !pActor->GetInventory())
		{
			CryLogAlways("[CoopTest] coop_test_ammo: no such player or ammo");
			return;
		}
		const int count = atoi(pArgs->GetArg(3));
		pActor->GetInventory()->SetAmmoCount(pAmmo, count);
		CActor* pTarget = static_cast<CActor*>(pActor);
		if (!pActor->IsClient() && pTarget->GetChannelId())
			pTarget->GetGameObject()->InvokeRMI(CActor::ClSetAmmo(), CActor::AmmoParams(pAmmo->GetName(), count), eRMI_ToClientChannel, pTarget->GetChannelId());
		CryLogAlways("[CoopTest] %s carries %d %s now", pActor->GetEntity()->GetName(), count, pAmmo->GetName());
	}

	// coop_test_give <player> <item class>: the server gives him one (as
	// a pickup: a LAW, C4 with its detonator)
	void CmdTestGive(IConsoleCmdArgs* pArgs)
	{
		IActor* pActor = pArgs->GetArgCount() > 2 && gEnv->bServer ? ActorByName(pArgs->GetArg(1)) : 0;
		if (!pActor || !gEnv->pEntitySystem->GetClassRegistry()->FindClass(pArgs->GetArg(2)))
		{
			CryLogAlways("[CoopTest] coop_test_give: no such player or item class");
			return;
		}
		const EntityId id = g_pGame->GetIGameFramework()->GetIItemSystem()->GiveItem(pActor, pArgs->GetArg(2), false, false, true);
		CryLogAlways("[CoopTest] %s given a %s: %s", pActor->GetEntity()->GetName(), pArgs->GetArg(2), id ? "ok" : "refused");
	}

	// coop_test_take <player> <item class>: the server takes his one away (the
	// item removed: every game's inventory lets it go; a LAW never opened
	// cannot be dropped)
	void CmdTestTake(IConsoleCmdArgs* pArgs)
	{
		IActor* pActor = pArgs->GetArgCount() > 2 && gEnv->bServer ? ActorByName(pArgs->GetArg(1)) : 0;
		IEntityClass* pClass = pActor ? gEnv->pEntitySystem->GetClassRegistry()->FindClass(pArgs->GetArg(2)) : 0;
		const EntityId id = pClass && pActor->GetInventory() ? pActor->GetInventory()->GetItemByClass(pClass) : 0;
		if (id)
			gEnv->pEntitySystem->RemoveEntity(id);
		// (and not given back by the loadout catch-up: the host has one)
		if (pActor && pClass)
		{
			CoopAI::LoadoutGiven(pActor->GetEntityId(), pClass->GetName());
			if (!stricmp(pClass->GetName(), "C4"))
				CoopAI::LoadoutGiven(pActor->GetEntityId(), "ammo:c4explosive");
		}
		CryLogAlways("[CoopTest] %s's %s taken away: %s (%u)", pActor ? pActor->GetEntity()->GetName() : "?", pArgs->GetArgCount() > 2 ? pArgs->GetArg(2) : "?",
			id ? "ok" : "he has none", (unsigned)id);
	}

	// coop_test_arms: what this game's player carries for vehicles (the LAW's
	// rockets, C4), what is in his hands
	void CmdTestArms(IConsoleCmdArgs*)
	{
		CPlayer* pMe = LocalPlayer();
		if (!pMe)
			return;
		IItem* pCurrent = pMe->GetCurrentItem();
		IItem* pLaw = ItemOf(pMe, "LAW");
		CryLogAlways("[CoopTest] arms: LAW %d (%d rockets), C4 %d (%d charges), detonator %d; in hand %s; the LAW's id %u", pLaw ? 1 : 0, Rockets(pMe),
			ItemOf(pMe, "C4") ? 1 : 0, Charges(pMe), ItemOf(pMe, "Detonator") ? 1 : 0, pCurrent ? pCurrent->GetEntity()->GetClass()->GetName() : "nothing",
			pLaw ? (unsigned)pLaw->GetEntityId() : 0u);
	}

	string EngineStateOf(IVehicle* pVehicle)
	{
		// (every movement of the game's vehicles is one of the game's)
		CVehicleMovementBase* pMovement = static_cast<CVehicleMovementBase*>(pVehicle->GetMovement());
		return pMovement ? pMovement->CoopEngineState() : string("no movement");
	}

	// the vehicles near the host's player (all: everywhere): name, class, distance,
	// seats (who sits there), the engine and its sounds
	void CmdTestVehicles(IConsoleCmdArgs* pArgs)
	{
		IActor* pHost = g_pGame->GetIGameFramework()->GetClientActor();
		IVehicleSystem* pVS = g_pGame->GetIGameFramework()->GetIVehicleSystem();
		if (!pHost || !pVS)
			return;
		const bool all = pArgs->GetArgCount() > 1 && !stricmp(pArgs->GetArg(1), "all");
		const Vec3 me = pHost->GetEntity()->GetWorldPos();
		IVehicleIteratorPtr it = pVS->CreateVehicleIterator();
		while (IVehicle* pVehicle = it->Next())
		{
			IEntity* pEntity = pVehicle->GetEntity();
			const float d = pEntity->GetWorldPos().GetDistance(me);
			if (d > 400.0f && !all)
				continue;
			string seats;
			for (unsigned int i = 1; i <= pVehicle->GetSeatCount(); ++i)
				if (IVehicleSeat* pSeat = pVehicle->GetSeatById((TVehicleSeatId)i))
					seats += string().Format(" %d:%s%s%s=%s", i, pSeat->GetSeatName(), pSeat->IsDriver() ? "(driver)" : "", pSeat->IsGunner() ? "(gunner)" : "",
						pSeat->GetPassenger() ? NameOf(pSeat->GetPassenger()) : "-");
			// its own AI (an AI vehicle moves by it) and its driver's
			IActor* pDriver = pVehicle->GetDriver();
			IAIObject* pAI = pEntity->GetAI();
			IAIObject* pDriverAI = pDriver ? pDriver->GetEntity()->GetAI() : 0;
			string ai = pAI ? string().Format("ai %s", pAI->IsEnabled() ? "on" : "off") : string("no ai");
			if (pDriver && !pDriver->IsPlayer())
				ai += string().Format(", AI driver's ai %s", pDriverAI ? (pDriverAI->IsEnabled() ? "on" : "off") : "none");
			CryLogAlways("[CoopTest] vehicle %s %s at %.0f m (%.0f %.0f %.0f)%s%s; %s; %s", pEntity->GetName(), pEntity->GetClass()->GetName(), d,
				pEntity->GetWorldPos().x, pEntity->GetWorldPos().y, pEntity->GetWorldPos().z, pVehicle->IsDestroyed() ? " destroyed" : pEntity->IsHidden() ? " hidden" : "", seats.c_str(),
				ai.c_str(), EngineStateOf(pVehicle).c_str());
		}
	}

	// coop_test_silencer <player> [0]: a silencer on (off) the weapon in his hands (server)
	void CmdTestSilencer(IConsoleCmdArgs* pArgs)
	{
		IActor* pActor = pArgs->GetArgCount() > 1 ? ActorByName(pArgs->GetArg(1)) : 0;
		CItem* pItem = pActor ? static_cast<CItem*>(pActor->GetCurrentItem()) : 0;
		if (!pItem || !gEnv->bServer)
		{
			CryLogAlways("[CoopTest] coop_test_silencer: no such player or nothing in his hands");
			return;
		}
		const bool on = pArgs->GetArgCount() < 3 || atoi(pArgs->GetArg(2)) != 0;
		const char* name = !stricmp(pItem->GetEntity()->GetClass()->GetName(), "SOCOM") ? "SOCOMSilencer" : "Silencer";
		pItem->AttachAccessory(name, on, true, true);
		CryLogAlways("[CoopTest] %s on %s's %s: %s", name, pActor->GetEntity()->GetName(), pItem->GetEntity()->GetClass()->GetName(),
			pItem->GetAccessory(name) ? "attached" : "not attached");
	}

	// coop_test_deactivate: this game's window stops being the active one of
	// its thread, as when its player went to another window: a hidden, empty
	// window of the thread becomes its active one (the test window's hook
	// lets only that one be active; it stays until the game ends, a destroyed
	// active window would hand activation on). A test game is never the
	// foreground one, so nothing changes for the person at the PC
	// (SetActiveWindow(0) and joining the input of a thread without windows
	// left the game's window active)
	void CmdTestDeactivate(IConsoleCmdArgs*)
	{
		static HWND s_hOther = 0;
		const HWND hGame = gEnv->pRenderer ? (HWND)gEnv->pRenderer->GetHWND() : 0;
		const HWND before = GetActiveWindow();
		if (!s_hOther)
		{
			WNDCLASSA wc = {};
			wc.lpfnWndProc = DefWindowProcA;
			wc.hInstance = GetModuleHandleA(0);
			wc.lpszClassName = COOP_TEST_INACTIVE_CLASS;
			RegisterClassA(&wc);
			s_hOther = CreateWindowExA(WS_EX_TOOLWINDOW, COOP_TEST_INACTIVE_CLASS, "", WS_POPUP, -32000, -32000, 1, 1, 0, 0, wc.hInstance, 0);
		}
		if (s_hOther)
			SetActiveWindow(s_hOther);
		CryLogAlways("[CoopTest] coop_test_deactivate: active window %p -> %p (the game's %p, the empty one %p)", before, GetActiveWindow(),
			hGame, s_hOther);
	}

	// coop_test_onehand <player>: his weapon in the one-hand pose, as a pick-up
	// cut short leaves it (this game only; the left hand's watch takes it back)
	void CmdTestOneHand(IConsoleCmdArgs* pArgs)
	{
		IActor* pActor = pArgs->GetArgCount() > 1 ? ActorByName(pArgs->GetArg(1)) : 0;
		CItem* pItem = pActor ? static_cast<CItem*>(pActor->GetCurrentItem()) : 0;
		if (!pItem)
		{
			CryLogAlways("[CoopTest] coop_test_onehand: no such player or nothing in his hands");
			return;
		}
		// "grab": his body as if the left hand held something up (what holding
		// a grenade or a caught object plays)
		if (pArgs->GetArgCount() > 2 && !stricmp(pArgs->GetArg(2), "grab"))
		{
			static_cast<CActor*>(pActor)->PlayAction("hold_grenade", "ignore", true);
			CryLogAlways("[CoopTest] %s holds his left hand up", pActor->GetEntity()->GetName());
			return;
		}
		pItem->PlayAction(g_pItemStrings->offhand_on);
		pItem->SetActionSuffix("akimbo_");
		CryLogAlways("[CoopTest] %s's %s in one hand", pActor->GetEntity()->GetName(), pItem->GetEntity()->GetClass()->GetName());
	}

	// coop_test_anim <player>: his animation graph as this game plays it (the
	// inputs that are not at their defaults), his weapon's action suffix and
	// his left hand's state
	void CmdTestAnim(IConsoleCmdArgs* pArgs)
	{
		IActor* pActor = pArgs->GetArgCount() > 1 ? ActorByName(pArgs->GetArg(1)) : 0;
		IAnimationGraphState* pState = pActor ? pActor->GetAnimationGraphState() : 0;
		if (!pState)
		{
			CryLogAlways("[CoopTest] coop_test_anim: no such player or no animation graph");
			return;
		}
		// coop_test_anim <player> <input> <value>: sets it first
		if (pArgs->GetArgCount() > 3)
			pState->SetInput(pState->GetInputId(pArgs->GetArg(2)), pArgs->GetArg(3));
		string inputs;
		for (int i = 0; i < 256; ++i)
		{
			const char* name = pState->GetInputName((IAnimationGraphState::InputID)i);
			if (!name)
				break;
			if (pState->IsDefaultInputValue((IAnimationGraphState::InputID)i))
				continue;
			char value[256] = "";
			pState->GetInput((IAnimationGraphState::InputID)i, value);
			inputs += string().Format(" %s=%s", name, value);
		}
		CItem* pItem = static_cast<CItem*>(pActor->GetCurrentItem());
		COffHand* pOffHand = static_cast<COffHand*>(static_cast<CActor*>(pActor)->GetWeaponByClass(CItem::sOffHandClass));
		CryLogAlways("[CoopTest] anim %s: state %s;%s; item %s suffix '%s'; left hand 0x%x", pActor->GetEntity()->GetName(),
			pState->GetCurrentStateName(), inputs.c_str(), pItem ? pItem->GetEntity()->GetClass()->GetName() : "-",
			pItem ? pItem->GetActionSuffix(0) : "", pOffHand ? (unsigned)pOffHand->GetOffHandState() : 0u);
	}

	// coop_test_key <action> <1|0>: this game's player presses (lets go of)
	// a key's action, as the keyboard does (grenade, use, attack1...)
	void CmdTestKey(IConsoleCmdArgs* pArgs)
	{
		CPlayer* pPlayer = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
		if (!pPlayer || pArgs->GetArgCount() < 3)
		{
			CryLogAlways("[CoopTest] coop_test_key: no player here, or no action and 1/0");
			return;
		}
		// (in a vehicle: v_attack1, v_attack2, v_rotateyaw, v_rotatepitch <value>
		// go to the vehicle as its client's keys and mouse do)
		if (IVehicle* pVehicle = !strnicmp(pArgs->GetArg(1), "v_", 2) ? pPlayer->GetLinkedVehicle() : 0)
		{
			const char* name = pArgs->GetArg(1) + 2;
			const int action = !stricmp(name, "attack1") ? eVAI_Attack1 : !stricmp(name, "attack2") ? eVAI_Attack2
				: !stricmp(name, "rotateyaw") ? eVAI_RotateYaw : !stricmp(name, "rotatepitch") ? eVAI_RotatePitch : -1;
			const float value = (float)atof(pArgs->GetArg(2));
			if (action >= 0)
				pVehicle->OnAction(action, value != 0.0f ? eAAM_OnPress : eAAM_OnRelease, value, pPlayer->GetEntityId());
			CryLogAlways("[CoopTest] %s in %s: %s %.2f%s", pPlayer->GetEntity()->GetName(), pVehicle->GetEntity()->GetName(), pArgs->GetArg(1), value, action < 0 ? " (no such vehicle action)" : "");
			return;
		}
		const bool press = atoi(pArgs->GetArg(2)) != 0;
		Press(pPlayer, ActionId(pArgs->GetArg(1)), press);
		CryLogAlways("[CoopTest] %s %s %s", pPlayer->GetEntity()->GetName(), press ? "presses" : "lets go of", pArgs->GetArg(1));
	}

	// coop_test_view yaw [pitch]: this game's player looks that way (radians,
	// the game's own yaw: 0 north, toward -x as it grows)
	void CmdTestView(IConsoleCmdArgs* pArgs)
	{
		CPlayer* pPlayer = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
		if (!pPlayer || pArgs->GetArgCount() < 2)
			return;
		const float yaw = (float)atof(pArgs->GetArg(1));
		const float pitch = pArgs->GetArgCount() > 2 ? (float)atof(pArgs->GetArg(2)) : 0.0f;
		pPlayer->SetViewRotation(Quat::CreateRotationXYZ(Ang3(pitch, 0.0f, yaw)));
		CryLogAlways("[CoopTest] %s looks yaw %.2f pitch %.2f", pPlayer->GetEntity()->GetName(), yaw, pitch);
	}

	// coop_test_sounds [radius]: every sound that plays on an entity near
	// this game's player (its name, the entity, looping or not): a fire loop
	// that never ends (the user's game of 2026-10-17)
	void CmdTestSounds(IConsoleCmdArgs* pArgs)
	{
		IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor();
		const float radius = pArgs->GetArgCount() > 1 ? (float)atof(pArgs->GetArg(1)) : 150.0f;
		const Vec3 at = pMe ? pMe->GetEntity()->GetWorldPos() : Vec3(ZERO);
		int n = 0, loops = 0;
		IEntityItPtr it = gEnv->pEntitySystem->GetEntityIterator();
		it->MoveFirst();
		while (IEntity* pEntity = it->Next())
		{
			if (pEntity->IsGarbage() || (pMe && pEntity->GetWorldPos().GetDistance(at) > radius))
				continue;
			IEntitySoundProxy* pProxy = (IEntitySoundProxy*)pEntity->GetProxy(ENTITY_PROXY_SOUND);
			if (!pProxy)
				continue;
			for (uint32 i = 0; i < 64; ++i)
			{
				ISound* pSound = pProxy->GetSoundByIndex(i);
				if (!pSound)
					break;
				if (!pSound->IsPlaying() && !pSound->IsPlayingVirtual())
					continue;
				const bool loop = (pSound->GetFlags() & FLAG_SOUND_LOOP) != 0;
				++n;
				loops += loop;
				CryLogAlways("[CoopTest] sound %s on %s (%s) %s%s, %.0f m off", pSound->GetName(), pEntity->GetName(), pEntity->GetClass()->GetName(),
					loop ? "LOOP" : "once", pSound->IsPlaying() ? "" : " (virtual)", pEntity->GetWorldPos().GetDistance(at));
			}
		}
		CryLogAlways("[CoopTest] sounds playing within %.0f m: %d (%d looping)", radius, n, loops);
	}

	// coop_test_cam: this game's camera (where, which way), the view it
	// comes from, the player's vehicle seat and its view
	void CmdTestCam(IConsoleCmdArgs*)
	{
		const CCamera& cam = gEnv->pSystem->GetViewCamera();
		const Vec3 p = cam.GetPosition(), d = cam.GetViewdir();
		IViewSystem* pViews = g_pGame->GetIGameFramework()->GetIViewSystem();
		IView* pView = pViews ? pViews->GetActiveView() : 0;
		const SViewParams* pParams = pView ? pView->GetCurrentParams() : 0;
		IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor();
		IVehicle* pVehicle = pMe ? pMe->GetLinkedVehicle() : 0;
		IVehicleSeat* pSeat = pVehicle ? pVehicle->GetSeatForPassenger(pMe->GetEntityId()) : 0;
		IVehicleView* pSeatView = pSeat ? pSeat->GetView(pSeat->GetCurrentView()) : 0;
		const float water = gEnv->p3DEngine->GetWaterLevel(&p);
		CryLogAlways("[CoopTest] water there %.1f (%s)", water, water > WATER_LEVEL_UNKNOWN && p.z < water ? "UNDER WATER" : "above");
		CryLogAlways("[CoopTest] camera (%.1f, %.1f, %.1f) looking (%.2f, %.2f, %.2f) fov %.2f; view of %s (params at %.1f %.1f %.1f); me at %s; vehicle %s at %s seat %s view %d %s",
			p.x, p.y, p.z, d.x, d.y, d.z, cam.GetFov(), pView ? NameOf(pView->GetLinkedId()) : "-",
			pParams ? pParams->position.x : 0.0f, pParams ? pParams->position.y : 0.0f, pParams ? pParams->position.z : 0.0f,
			pMe ? Vec(pMe->GetEntity()->GetWorldPos()).c_str() : "-", pVehicle ? pVehicle->GetEntity()->GetName() : "-",
			pVehicle ? Vec(pVehicle->GetEntity()->GetWorldPos()).c_str() : "-", pSeat ? pSeat->GetSeatName() : "-",
			pSeat ? (int)pSeat->GetCurrentView() : -1, pSeatView ? (pSeatView->IsThirdPerson() ? "third person" : "first person") : "-");
	}

	// coop_test_vehview: this game's player in a vehicle takes the seat's next
	// view (first person / third person), as the view key does
	void CmdTestVehView(IConsoleCmdArgs*)
	{
		IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor();
		IVehicle* pVehicle = pMe ? pMe->GetLinkedVehicle() : 0;
		if (!pVehicle)
		{
			CryLogAlways("[CoopTest] coop_test_vehview: not in a vehicle");
			return;
		}
		IVehicleSeat* pSeat = pVehicle->GetSeatForPassenger(pMe->GetEntityId());
		if (!pSeat)
			return;
		const TVehicleViewId next = pSeat->GetNextView(pSeat->GetCurrentView());
		const bool ok = pSeat->SetView(next);
		CryLogAlways("[CoopTest] view %d in %s's %s: %s", (int)next, pVehicle->GetEntity()->GetName(), pSeat->GetSeatName(), ok ? "set" : "refused");
	}

	// coop_test_grid [x y z] [radius] [x y z]: the squares the companion
	// finds its way round on, around a place (this game's player by
	// default), one log line a row: # the body does not fit, . it does, o
	// a light loose thing to push aside, @ the place, and with a second
	// place the way found there (* its corners)
	void CmdTestGrid(IConsoleCmdArgs* pArgs)
	{
		Vec3 at(ZERO);
		int arg = 1;
		if (pArgs->GetArgCount() >= 4)
		{
			at = Vec3((float)atof(pArgs->GetArg(1)), (float)atof(pArgs->GetArg(2)), (float)atof(pArgs->GetArg(3)));
			arg = 4;
		}
		else if (IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor())
			at = pMe->GetEntity()->GetWorldPos();
		const float radius = clamp_tpl(pArgs->GetArgCount() > arg ? (float)atof(pArgs->GetArg(arg)) : 8.0f, 2.0f, 16.0f);
		GridBegin(0, at, radius);
		std::vector<Vec3> way;
		int looked = 0;
		if (pArgs->GetArgCount() >= arg + 4)
		{
			const Vec3 to((float)atof(pArgs->GetArg(arg + 1)), (float)atof(pArgs->GetArg(arg + 2)), (float)atof(pArgs->GetArg(arg + 3)));
			const bool ok = GridPath(at, to, way, &looked);
			CryLogAlways("[CoopTest] grid way from (%.1f %.1f) to (%.1f %.1f): %s, %d squares looked at", at.x, at.y, to.x, to.y,
				ok ? string().Format("%d corners, %.1f m", (int)way.size(), WayLeftOf(at, way)).c_str() : "none", looked);
			for (size_t i = 0; i < way.size(); ++i)
				CryLogAlways("[CoopTest] grid corner %d: %.1f %.1f %.1f", (int)i, way[i].x, way[i].y, way[i].z);
		}
		const SGrid& g = s_grid;
		CryLogAlways("[CoopTest] grid around (%.1f %.1f %.1f), %d x %d squares of %.1f m, rows north (+y) first, west (-x) left",
			at.x, at.y, at.z, g.n, g.n, g.cell);
		for (int cy = g.n - 1; cy >= 0; --cy)
		{
			string row;
			for (int cx = 0; cx < g.n; ++cx)
			{
				const int i = cy * g.n + cx;
				char c = GridFree(cx, cy) ? (g.cost[i] > 1 ? 'o' : '.') : '#';
				for (size_t k = 0; k < way.size(); ++k)
					if (GridIndex(way[k]) == i)
						c = '*';
				if (GridIndex(at) == i)
					c = '@';
				row += c;
			}
			CryLogAlways("[CoopTest] grid %+5.1f |%s|", g.y0 + (cy + 0.5f) * g.cell - at.y, row.c_str());
		}
	}

	// coop_test_findobj [x y z] [radius] [filter]: the physical things near a
	// place (this game's player by default): what they are (a level brush's
	// model, an entity), where, their parts and how many breakable joints
	// hold them (a building that collapses has them)
	void CmdTestFindObj(IConsoleCmdArgs* pArgs)
	{
		Vec3 at(ZERO);
		int arg = 1;
		if (pArgs->GetArgCount() >= 4)
		{
			at = Vec3((float)atof(pArgs->GetArg(1)), (float)atof(pArgs->GetArg(2)), (float)atof(pArgs->GetArg(3)));
			arg = 4;
		}
		else if (IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor())
			at = pMe->GetEntity()->GetWorldPos();
		const float radius = pArgs->GetArgCount() > arg ? (float)atof(pArgs->GetArg(arg)) : 15.0f;
		const char* filter = pArgs->GetArgCount() > arg + 1 ? pArgs->GetArg(arg + 1) : "";
		IPhysicalEntity** list = 0;
		const int n = gEnv->pPhysicalWorld->GetEntitiesInBox(at - Vec3(radius), at + Vec3(radius), list, ent_static | ent_rigid | ent_sleeping_rigid);
		int shown = 0, withJoints = 0;
		for (int i = 0; i < n && shown < 40; ++i)
		{
			IPhysicalEntity* pPhys = list[i];
			pe_params_foreign_data fd;
			pPhys->GetParams(&fd);
			string what = "?";
			Vec3 pos(ZERO);
			pe_status_pos sp;
			if (pPhys->GetStatus(&sp))
				pos = sp.pos;
			if (fd.iForeignData == PHYS_FOREIGN_ID_STATIC && fd.pForeignData)
			{
				IRenderNode* pNode = (IRenderNode*)fd.pForeignData;
				IStatObj* pObj = pNode->GetEntityStatObj(0);
				what.Format("brush %s", pObj ? pObj->GetFilePath() : pNode->GetName());
			}
			else if (fd.iForeignData == PHYS_FOREIGN_ID_ENTITY && fd.pForeignData)
			{
				IEntity* pEntity = (IEntity*)fd.pForeignData;
				IStatObj* pObj = pEntity->GetStatObj(0);
				what.Format("entity %s (%s) %s", pEntity->GetName(), pEntity->GetClass()->GetName(), pObj ? pObj->GetFilePath() : "");
			}
			else
				what.Format("foreign %d", fd.iForeignData);
			if (*filter && !CryStringUtils::stristr(what.c_str(), filter))
				continue;
			pe_status_nparts np;
			const int parts = pPhys->GetStatus(&np);
			int joints = 0, breakable = 0, broken = 0;
			for (int j = 0; j < 256; ++j)
			{
				pe_params_structural_joint sj;
				sj.idx = j;
				if (!pPhys->GetParams(&sj))
					break;
				++joints;
				if (sj.bBreakable)
					++breakable;
				if (sj.bBroken)
					++broken;
			}
			if (joints)
				++withJoints;
			CryLogAlways("[CoopTest] %s at (%.1f, %.1f, %.1f) %.0f m: type %d, %d parts, %d joints (%d breakable, %d broken)", what.c_str(),
				pos.x, pos.y, pos.z, pos.GetDistance(at), (int)pPhys->GetType(), parts, joints, breakable, broken);
			++shown;
		}
		CryLogAlways("[CoopTest] findobj: %d physical things within %.0f m of (%.0f, %.0f, %.0f), %d shown, %d with joints", n, radius, at.x, at.y, at.z, shown, withJoints);
	}

	// coop_test_cover <player> x y z <threat>[,<threat>...] [old]: the cover the
	// host's game names for him as if he stood there, against those (the
	// first one the hard one), and whether it lies inside a vehicle; "old":
	// the places as before 2026-10-26 (the user's gate: the LTV's middle)
	void CmdTestCover(IConsoleCmdArgs* pArgs)
	{
		IActor* pAgent = pArgs->GetArgCount() > 5 && gEnv->bServer ? ActorByName(pArgs->GetArg(1)) : 0;
		if (!pAgent)
		{
			CryLogAlways("[CoopTest] coop_test_cover: no such player (server only)");
			return;
		}
		const Vec3 from((float)atof(pArgs->GetArg(2)), (float)atof(pArgs->GetArg(3)), (float)atof(pArgs->GetArg(4)));
		std::vector<IActor*> threats;
		string names = pArgs->GetArg(5);
		for (int start = 0; start <= (int)names.length(); )
		{
			int end = start;
			while (end < (int)names.length() && names[end] != ',')
				++end;
			if (end > start)
				if (IActor* pThreat = ActorByName(names.substr(start, end - start).c_str()))
					threats.push_back(pThreat);
			start = end + 1;
		}
		s_coverOldRules = pArgs->GetArgCount() > 6 && !stricmp(pArgs->GetArg(6), "old");
		std::vector<Vec3> path, avoid;
		Vec3 cover(ZERO);
		int peek = 3;
		bool prone = false;
		const bool found = !threats.empty() && FindCover(pAgent, threats, 1, Vec3(ZERO), 0.0f, avoid, path, cover, peek, prone, &from);
		const bool old = s_coverOldRules;
		s_coverOldRules = false;
		// inside a vehicle's box (its local bounds on the map)?
		string in = "no vehicle";
		IVehicleIteratorPtr pCars = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pCar = pCars->Next())
		{
			AABB box;
			pCar->GetEntity()->GetLocalBounds(box);
			const Vec3 local = pCar->GetEntity()->GetWorldTM().GetInverted() * cover;
			if (found && local.x >= box.min.x && local.x <= box.max.x && local.y >= box.min.y && local.y <= box.max.y && local.z >= box.min.z - 1.0f && local.z <= box.max.z)
				in.Format("inside %s", pCar->GetEntity()->GetName());
		}
		CryLogAlways("[CoopTest] cover%s for %s from (%.1f %.1f %.1f) against %s: %s", old ? " (old rules)" : "", pAgent->GetEntity()->GetName(), from.x, from.y, from.z,
			names.c_str(), found ? string().Format("at %.1f %.1f %.1f, %d points, peek %d%s; %s", cover.x, cover.y, cover.z, (int)path.size(), peek,
				prone ? ", lying" : "", in.c_str()).c_str() : "none found");
	}

	// coop_test_ladders [x y z] [radius]: the ladders round a place as the
	// companion finds them (IsLadderUsable's sums, the floor off each top)
	void CmdTestLadders(IConsoleCmdArgs* pArgs)
	{
		Vec3 at(ZERO);
		int arg = 1;
		if (pArgs->GetArgCount() >= 4)
		{
			at.Set((float)atof(pArgs->GetArg(1)), (float)atof(pArgs->GetArg(2)), (float)atof(pArgs->GetArg(3)));
			arg = 4;
		}
		else if (IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor())
			at = pMe->GetEntity()->GetWorldPos();
		const float radius = pArgs->GetArgCount() > arg ? (float)atof(pArgs->GetArg(arg)) : 15.0f;
		std::vector<SLadder> found;
		LaddersNear(at, radius, radius, radius, found);
		CryLogAlways("[CoopTest] %d ladders within %.0f m of %.1f %.1f %.1f (mat_ladder %d)", (int)found.size(), radius, at.x, at.y, at.z, LadderSurface());
		for (size_t i = 0; i < found.size(); ++i)
		{
			const SLadder& l = found[i];
			CryLogAlways("[CoopTest] ladder top %.2f %.2f %.2f bottom %.2f %.2f %.2f dir %.3f %.3f up.z %.3f floor %.2f", l.top.x, l.top.y, l.top.z,
				l.bottom.x, l.bottom.y, l.bottom.z, l.orient.x, l.orient.y, l.up.z, l.floorZ);
		}
	}

	// coop_test_rays x1 y1 z1 x2 y2 z2: everything a ray from the one point to
	// the other meets (what hides one there from one here): each hit's
	// surface, its pierceability (a bullet's is 7: it flies through more),
	// what the eyes and the feet make of it, and what it is
	void CmdTestRays(IConsoleCmdArgs* pArgs)
	{
		if (pArgs->GetArgCount() < 7)
			return;
		const Vec3 a((float)atof(pArgs->GetArg(1)), (float)atof(pArgs->GetArg(2)), (float)atof(pArgs->GetArg(3)));
		const Vec3 b((float)atof(pArgs->GetArg(4)), (float)atof(pArgs->GetArg(5)), (float)atof(pArgs->GetArg(6)));
		ray_hit hits[12];
		for (int i = 0; i < 12; ++i)
		{
			hits[i].dist = -1.0f;
			hits[i].pCollider = 0;
		}
		gEnv->pPhysicalWorld->RayWorldIntersection(a, b - a, ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid | ent_living,
			rwi_pierceability0 | rwi_colltype_any, hits, 12);
		ISurfaceTypeManager* pTypes = gEnv->p3DEngine->GetMaterialManager()->GetSurfaceTypeManager();
		int n = 0;
		for (int i = 0; i < 12; ++i)
		{
			if (hits[i].dist < 0.0f || !hits[i].pCollider)
				continue;
			++n;
			ISurfaceType* pType = pTypes->GetSurfaceType(hits[i].surface_idx);
			string what = hits[i].bTerrain ? "terrain" : "?";
			pe_params_foreign_data fd;
			if (!hits[i].bTerrain && hits[i].pCollider->GetParams(&fd))
			{
				if (fd.iForeignData == PHYS_FOREIGN_ID_STATIC && fd.pForeignData)
				{
					IRenderNode* pNode = (IRenderNode*)fd.pForeignData;
					IStatObj* pObj = pNode->GetEntityStatObj(0);
					what.Format("brush %s", pObj ? pObj->GetFilePath() : pNode->GetName());
				}
				else if (fd.iForeignData == PHYS_FOREIGN_ID_ENTITY && fd.pForeignData)
					what.Format("entity %s (%s)", ((IEntity*)fd.pForeignData)->GetName(), ((IEntity*)fd.pForeignData)->GetClass()->GetName());
			}
			// (as FirstBlock makes it: the ground stops eyes and rounds, a body rounds)
			int through = Through(hits[i].surface_idx);
			if (hits[i].bTerrain)
				through &= ~(eT_See | eT_Shoot);
			if (hits[i].pCollider->GetType() == PE_LIVING || hits[i].pCollider->GetType() == PE_ARTICULATED)
				through &= ~eT_Shoot;
			CryLogAlways("[CoopTest] ray hit %.2f m at (%.2f, %.2f, %.2f): %s, pierceability %d, eyes %s, feet %s, rounds %s; %s (type %d)", hits[i].dist,
				hits[i].pt.x, hits[i].pt.y, hits[i].pt.z, pType ? pType->GetName() : "?", pType ? pType->GetPhyscalParams().pierceability : -1,
				(through & eT_See) ? "through" : "stopped", (through & eT_Walk) ? "through" : "stopped",
				(through & eT_Shoot) ? "through" : "stopped", what.c_str(), (int)hits[i].pCollider->GetType());
		}
		CryLogAlways("[CoopTest] rays: %d hits from (%.1f, %.1f, %.1f) to (%.1f, %.1f, %.1f), %.1f m", n, a.x, a.y, a.z, b.x, b.y, b.z, a.GetDistance(b));
	}

	// coop_test_physvars [name value]: the physics' settings that decide
	// breaking (and sets one: multiplayer, breakscale, playerscanbreak)
	void CmdTestPhysVars(IConsoleCmdArgs* pArgs)
	{
		PhysicsVars* pVars = gEnv->pPhysicalWorld->GetPhysVars();
		if (pArgs->GetArgCount() >= 3)
		{
			const char* name = pArgs->GetArg(1);
			const float value = (float)atof(pArgs->GetArg(2));
			if (!stricmp(name, "multiplayer"))
				pVars->bMultiplayer = (int)value;
			else if (!stricmp(name, "breakscale"))
				pVars->breakImpulseScale = value;
			else if (!stricmp(name, "playerscanbreak"))
				pVars->bPlayersCanBreak = (int)value;
		}
		CryLogAlways("[CoopTest] physics: multiplayer %d, breakImpulseScale %.3f, playersCanBreak %d, tickBreakable %.3f, breakOnValidation %d, logStructureChanges %d; bMultiplayer %d, bServer %d",
			pVars->bMultiplayer, pVars->breakImpulseScale, pVars->bPlayersCanBreak, pVars->tickBreakable, pVars->bBreakOnValidation, pVars->bLogStructureChanges,
			(int)gEnv->bMultiplayer, (int)gEnv->bServer);
	}

	// coop_test_vehdamage [vehicle]: a vehicle's damage (this game's
	// player's by default): the whole and every component
	void CmdTestVehDamage(IConsoleCmdArgs* pArgs)
	{
		IVehicleSystem* pVehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
		IVehicle* pVehicle = 0;
		if (pArgs->GetArgCount() > 1)
		{
			if (IEntity* pEntity = gEnv->pEntitySystem->FindEntityByName(pArgs->GetArg(1)))
				pVehicle = pVehicles->GetVehicle(pEntity->GetId());
		}
		else if (IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor())
			pVehicle = pMe->GetLinkedVehicle();
		if (!pVehicle)
		{
			CryLogAlways("[CoopTest] coop_test_vehdamage: no such vehicle");
			return;
		}
		string parts;
		for (int i = 0; i < pVehicle->GetComponentCount(); ++i)
			if (IVehicleComponent* pComp = pVehicle->GetComponent(i))
				if (pComp->GetDamageRatio() > 0.0f)
				{
					string one;
					one.Format(" %s=%.2f", pComp->GetComponentName(), pComp->GetDamageRatio());
					parts += one;
				}
		CryLogAlways("[CoopTest] vehicle %s damage %.2f (major %.2f), wear %.2f (the host's %.2f), destroyed %d, components hit:%s", pVehicle->GetEntity()->GetName(),
			pVehicle->GetDamageRatio(false), pVehicle->GetDamageRatio(true), Wear(pVehicle), DamageOf(pVehicle), (int)pVehicle->IsDestroyed(), parts.empty() ? " none" : parts.c_str());
	}

	// coop_test_levelmodels: the campaign level's own models (Levels/<level>/
	// brush/*.cgf): how many the engine has, how many are its default ball
	void CmdTestLevelModels(IConsoleCmdArgs*)
	{
		ILevel* pLevel = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
		const char* name = pLevel ? pLevel->GetLevelInfo()->GetName() : "";
		const char* base = strrchr(name, '/');
		base = base ? base + 1 : name;
		if (strnicmp(base, "coop_", 5) == 0)
			base += 5;
		string mask;
		mask.Format("Levels/%s/brush/*.cgf", base);
		int found = 0, balls = 0;
		string ballNames;
		_finddata_t fd;
		intptr_t h = gEnv->pCryPak->FindFirst(mask.c_str(), &fd);
		if (h != -1)
		{
			do
			{
				string path;
				path.Format("Levels/%s/brush/%s", base, fd.name);
				IStatObj* pObj = gEnv->p3DEngine->LoadStatObj(path.c_str());
				if (!pObj || pObj->IsDefaultObject())
				{
					++balls;
					if (balls <= 5)
						ballNames += string(" ") + fd.name;
				}
				else
					++found;
			} while (gEnv->pCryPak->FindNext(h, &fd) >= 0);
			gEnv->pCryPak->FindClose(h);
		}
		CryLogAlways("[CoopTest] level models of %s: %d found, %d default balls%s", base, found, balls, ballNames.c_str());
	}

	// coop_test_enter <vehicle> <seat id>: the host's player gets in (server)
	void CmdTestEnter(IConsoleCmdArgs* pArgs)
	{
		IActor* pHost = g_pGame->GetIGameFramework()->GetClientActor();
		// coop_test_enter out [m/s]: the host gets out (jumps out of it going
		// that fast forward)
		if (pHost && pArgs->GetArgCount() > 1 && !stricmp(pArgs->GetArg(1), "out"))
		{
			IVehicle* pIn = pHost->GetLinkedVehicle();
			IVehicleSeat* pMine = pIn ? pIn->GetSeatForPassenger(pHost->GetEntityId()) : 0;
			IPhysicalEntity* pPhys = pIn ? pIn->GetEntity()->GetPhysics() : 0;
			if (pPhys && pArgs->GetArgCount() > 2)
			{
				pe_action_set_velocity v;
				v.v = pIn->GetEntity()->GetWorldTM().GetColumn1().GetNormalizedSafe(Vec3(0, 1, 0)) * (float)atof(pArgs->GetArg(2));
				pPhys->Action(&v);
				CryLogAlways("[CoopTest] %s set going %.1f m/s", pIn->GetEntity()->GetName(), v.v.GetLength());
			}
			const bool ok = pMine && pMine->Exit(false, true);
			CryLogAlways("[CoopTest] the host gets out: %s", ok ? "ok" : "not in a vehicle");
			return;
		}
		IEntity* pEntity = pArgs->GetArgCount() > 2 ? gEnv->pEntitySystem->FindEntityByName(pArgs->GetArg(1)) : 0;
		IVehicle* pVehicle = pEntity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(pEntity->GetId()) : 0;
		IVehicleSeat* pSeat = pVehicle ? pVehicle->GetSeatById((TVehicleSeatId)atoi(pArgs->GetArg(2))) : 0;
		if (!pHost || !pSeat || !gEnv->bServer)
		{
			CryLogAlways("[CoopTest] coop_test_enter: no such vehicle or seat");
			return;
		}
		const bool ok = pSeat->Enter(pHost->GetEntityId(), true);
		CryLogAlways("[CoopTest] the host gets into %s seat %s: %s", pEntity->GetName(), pSeat->GetSeatName(), ok ? "ok" : "refused");
	}

	// coop_test_vehinfo [m]: how this game updates the vehicles near its
	// player (seen, near, update slots)
	void CmdTestVehInfo(IConsoleCmdArgs* pArgs)
	{
		IActor* pMe = g_pGame->GetIGameFramework()->GetClientActor();
		if (!pMe)
			return;
		const float range = pArgs->GetArgCount() > 1 ? (float)atof(pArgs->GetArg(1)) : 100.0f;
		const Vec3 at = pMe->GetEntity()->GetWorldPos();
		IGameObject* pMine = pMe->GetGameObject();
		CryLogAlways("[CoopTest] vehinfo: me %s at (%.0f %.0f %.0f), my game object visible %d distant %d, channel %d", pMe->GetEntity()->GetName(),
			at.x, at.y, at.z, pMine ? (int)pMine->IsProbablyVisible() : -1, pMine ? (int)pMine->IsProbablyDistant() : -1, pMine ? (int)pMine->GetChannelId() : -1);
		IVehicleIteratorPtr pIt = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pVehicle = pIt->Next())
		{
			const float d = pVehicle->GetEntity()->GetWorldPos().GetDistance(at);
			if (d <= range)
				CryLogAlways("[CoopTest] vehinfo: %s %.0f m: %s", pVehicle->GetEntity()->GetName(), d, VehicleUpdateInfo(pVehicle).c_str());
		}
	}

	void CmdTestPath(IConsoleCmdArgs* pArgs)
	{
		IEntity* pTo = pArgs->GetArgCount() > 1 ? gEnv->pEntitySystem->FindEntityByName(pArgs->GetArg(1)) : 0;
		IActor* pFrom = g_pGame->GetIGameFramework()->GetClientActor();
		if (!pTo || !pFrom || !gEnv->bServer)
		{
			CryLogAlways("[CoopTest] coop_test_path: no such entity (or not the server)");
			return;
		}
		std::vector<Vec3> path;
		const CTimeValue t0 = gEnv->pTimer->GetAsyncTime();
		const bool ok = FindPath(pFrom->GetEntity()->GetWorldPos(), pTo->GetWorldPos(), path);
		string text;
		for (size_t i = 0; i < path.size(); ++i)
			text += string().Format(" (%.0f %.0f %.0f)", path[i].x, path[i].y, path[i].z);
		CryLogAlways("[CoopTest] way to %s (%.0f m): %s, %d points in %.1f ms:%s", pTo->GetName(),
			pFrom->GetEntity()->GetWorldPos().GetDistance(pTo->GetWorldPos()), ok ? "found" : "NONE", (int)path.size(),
			(gEnv->pTimer->GetAsyncTime() - t0).GetMilliSeconds(), text.c_str());
	}

	// the server: a place to put the companion by someone or his vehicle, that
	// far off: behind first, no wall between, something to stand on about as
	// high (a place worked out blind was behind a tunnel's wall, over nothing;
	// the tank's start, the user's game of 2026-10-26). False: none here
	bool SpotBeside(IActor* pAgent, IEntity* pBy, float out, Vec3& at)
	{
		const Matrix34& tm = pBy->GetWorldTM();
		const Vec3 c = tm.GetTranslation();
		Vec3 back = -tm.GetColumn1();
		back.z = 0.0f;
		back.NormalizeSafe(Vec3(0, -1, 0));
		const Vec3 side(-back.y, back.x, 0.0f);
		const Vec3 ways[] = { back, side, -side, -back, (back + side).GetNormalized(), (back - side).GetNormalized() };
		IPhysicalEntity* skip[2] = { pBy->GetPhysics(), pAgent->GetEntity()->GetPhysics() };
		const int ents = ent_static | ent_terrain;
		for (int i = 0; i < (int)(sizeof(ways) / sizeof(ways[0])); ++i)
		{
			const Vec3 there = c + ways[i] * out;
			ray_hit hit;
			// (a little beyond it, and what moves too: not into another vehicle)
			if (gEnv->pPhysicalWorld->RayWorldIntersection(c + Vec3(0, 0, 1.2f), ways[i] * (out + 0.5f), ents | ent_rigid | ent_sleeping_rigid | ent_living, WALK_GEOM, &hit, 1, skip, 2))
				continue;
			// (down from as high as the way above is clear: a roof is no floor)
			if (!gEnv->pPhysicalWorld->RayWorldIntersection(there + Vec3(0, 0, c.z - there.z + 1.2f), Vec3(0, 0, -4.2f), ents, WALK_GEOM, &hit, 1, skip, 2))
				continue;
			if (fabsf(hit.pt.z - c.z) > 3.0f)
				continue;
			// (nothing standing there, lower than the way above: into a low car's body
			// it throws the car, or is pressed through the ground, the review)
			const Vec3 floorAt = hit.pt;
			if (gEnv->pPhysicalWorld->RayWorldIntersection(there + Vec3(0, 0, c.z - there.z + 1.2f), Vec3(0, 0, -4.2f), ents | ent_rigid | ent_sleeping_rigid, WALK_GEOM, &hit, 1, skip, 2)
				&& hit.pt.z > floorAt.z + 0.3f)
				continue;
			at = floorAt + Vec3(0, 0, 0.3f);
			return true;
		}
		return false;
	}

	// how far off a vehicle (or a body) to put someone
	float OutOf(IEntity* pBy, bool vehicle)
	{
		if (!vehicle)
			return 2.5f;
		AABB box;
		pBy->GetLocalBounds(box);
		return max(max(box.max.x, -box.min.x), max(box.max.y, -box.min.y)) + 1.5f;
	}

	// the server: a story soldier of the player's own vehicle gives his seat up
	// to the companion (it can only be in that vehicle with him so). Hidden and
	// his AI off, as the level does with those it does not need; no state: he
	// comes back from a save made before, and gives it up again
	bool RetireCrew(IVehicle* pVehicle)
	{
		const char* crew = CrewOf(pVehicle);
		IEntity* pCrew = crew ? gEnv->pEntitySystem->FindEntityByName(crew) : 0;
		IActor* pActor = pCrew ? ActorOf(pCrew->GetId()) : 0;
		if (!pActor || pCrew->IsHidden())
			return false;
		// (the vehicle's script tells one with AI.theVehicle set to get out, a signal
		// his AI, off from here on, kept for when it is on again: back at the gun he
		// got out at once)
		SmartScriptTable pAITable;
		if (pCrew->GetScriptTable() && pCrew->GetScriptTable()->GetValue("AI", pAITable))
			pAITable->SetToNull("theVehicle");
		if (IVehicle* pIn = pActor->GetLinkedVehicle())
			if (IVehicleSeat* pSeat = pIn->GetSeatForPassenger(pCrew->GetId()))
				pSeat->Exit(false, true);
		pCrew->Hide(true);
		if (IAIObject* pAI = pCrew->GetAI())
			pAI->Event(AIEVENT_DISABLE, 0);
		CryLogAlways("[CoopAgent] %s makes room for the companion at the gun of %s", pCrew->GetName(), pVehicle->GetEntity()->GetName());
		return true;
	}

	// the server: nobody at the gun of the host's vehicle nor asking for it for a
	// minute (the companion turned off, its game gone, told to hold somewhere): the
	// story's soldier back at it. The next one to ask has him make room again (the
	// host had no gunner for the rest of the level, and the saves after it neither;
	// the review)
	float s_gunAskAt = -1000.0f;

	void RestoreCrew()
	{
		static float s_lookAt = 0.0f;
		const float now = Now();
		if (now < s_lookAt)
			return;
		s_lookAt = now + 2.0f;
		IVehicleSystem* pVehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
		IVehicleIteratorPtr pIt = pVehicles->CreateVehicleIterator();
		while (IVehicle* pVehicle = pIt->Next())
		{
			const char* crew = CrewOf(pVehicle);
			IEntity* pCrew = crew ? gEnv->pEntitySystem->FindEntityByName(crew) : 0;
			IActor* pActor = pCrew ? ActorOf(pCrew->GetId()) : 0;
			IActor* pDriver = pVehicle->GetDriver();
			if (!pActor || !pCrew->IsHidden() || pActor->GetHealth() <= 0 || pVehicle->IsDestroyed())
				continue;
			// (nobody at the wheel: nobody asks for its gun either; the minute from when
			// a player sits down: long on foot, the soldier was shown for the moment the
			// companion took to ask, the review)
			if (!pDriver || !pDriver->IsPlayer())
			{
				s_gunAskAt = now;
				continue;
			}
			for (unsigned int i = 1; i <= pVehicle->GetSeatCount(); ++i)
			{
				IVehicleSeat* pSeat = pVehicle->GetSeatById((TVehicleSeatId)i);
				if (!pSeat || !pSeat->IsGunner() || pSeat->IsDriver())
					continue;
				if (pSeat->GetPassenger())
				{
					s_gunAskAt = now;
					continue;
				}
				if (now - s_gunAskAt < 60.0f)
					continue;
				pCrew->Hide(false);
				if (IAIObject* pAI = pCrew->GetAI())
					pAI->Event(AIEVENT_ENABLE, 0);
				const bool in = pSeat->Enter(pCrew->GetId(), false);
				CryLogAlways("[CoopAgent] no companion at the gun: %s back at it in %s (%s)", pCrew->GetName(), pVehicle->GetEntity()->GetName(), in ? "seated" : "not seated");
				break;
			}
		}
	}

	// the server: a companion put next to a vehicle gets in a moment later
	struct SPendingEnter
	{
		EntityId agent, vehicle;
		float at;
		int tries;
		SPendingEnter(EntityId a, EntityId v, float t) : agent(a), vehicle(v), at(t), tries(0) {}
	};
	std::vector<SPendingEnter> s_enters;
	IVehicleSeat* FreeSeat(IVehicle* pVehicle);

	// next to a vehicle, from afar: not into its body (that threw the vehicle)
	void PutNextToVehicle(IActor* pAgent, IVehicle* pVehicle)
	{
		AABB box;
		pVehicle->GetEntity()->GetLocalBounds(box);
		const Matrix34& tm = pVehicle->GetEntity()->GetWorldTM();
		const Vec3 side = tm.GetColumn0().GetNormalizedSafe(Vec3(1, 0, 0)) * (max(box.max.x, -box.min.x) + 1.5f);
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->MovePlayer(static_cast<CActor*>(pAgent), tm.GetTranslation() + side + Vec3(0, 0, 0.5f), pAgent->GetEntity()->GetWorldAngles());
	}

	void UpdatePendingEnters()
	{
		for (size_t i = 0; i < s_enters.size(); )
		{
			if (Now() < s_enters[i].at)
			{
				++i;
				continue;
			}
			IActor* pAgent = ActorOf(s_enters[i].agent);
			IVehicle* pVehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(s_enters[i].vehicle);
			if (pAgent && pVehicle && pAgent->GetHealth() > 0 && !pAgent->GetLinkedVehicle() && !pVehicle->IsDestroyed())
			{
				// (a VTOL flies on meanwhile: next to it again, not in from afar)
				if (CrewOf(pVehicle) && pAgent->GetEntity()->GetWorldPos().GetDistance(pVehicle->GetEntity()->GetWorldPos()) > 8.0f && s_enters[i].tries < 3)
				{
					CoopAgent::ShieldFall(pAgent->GetEntityId(), 2.0f);
					PutNextToVehicle(pAgent, pVehicle);
					++s_enters[i].tries;
					s_enters[i].at = Now() + 0.5f;
					++i;
					continue;
				}
				if (IVehicleSeat* pSeat = FreeSeat(pVehicle))
				{
					const bool in = pSeat->Enter(pAgent->GetEntityId(), false);
					CryLogAlways("[CoopAgent] %s %s %s", pAgent->GetEntity()->GetName(), in ? "gets into" : "could not get into", pVehicle->GetEntity()->GetName());
				}
			}
			s_enters.erase(s_enters.begin() + i);
		}
	}

	IVehicleSeat* FreeSeat(IVehicle* pVehicle)
	{
		// the gun first (it fights from there), then a passenger's seat, the
		// wheel last
		IVehicleSeat* pPassenger = 0;
		IVehicleSeat* pAny = 0;
		for (unsigned int i = 1; i <= pVehicle->GetSeatCount(); ++i)
		{
			IVehicleSeat* pSeat = pVehicle->GetSeatById((TVehicleSeatId)i);
			if (!pSeat || pSeat->GetPassenger())
				continue;
			if (pSeat->IsGunner() && !pSeat->IsDriver())
				return pSeat;
			if (!pSeat->IsDriver() && !pPassenger)
				pPassenger = pSeat;
			if (!pAny)
				pAny = pSeat;
		}
		return pPassenger ? pPassenger : pAny;
	}
}

string CoopAgent::EngineState(IVehicle* pVehicle)
{
	return pVehicle ? EngineStateOf(pVehicle) : string();
}

const char* CoopBuildId();   // CoopBuildId.cpp

void CoopAgent::Init()
{
	// which build runs, for whoever reads the log (the autotester checks it
	// is the one it put there)
	{
		char dll[MAX_PATH] = "";
		GetModuleFileNameA((HMODULE)g_hInst, dll, MAX_PATH);
		CryLogAlways("[CoopBuild] version=%s build=%s built=%s_%s dll=%s", PROJECT_VERSION, CoopBuildId(), __DATE__, __TIME__, dll);
	}
	s_pCompanion = gEnv->pConsole->RegisterInt("coop_companion", 0, VF_DUMPTODISK,
		"Crysis Coop: 1 = the host's game starts an AI companion, a second player played by the game (or by an AI agent through MCP)");
	s_pAgent = gEnv->pConsole->RegisterInt("coop_agent", 0, 0, "Crysis Coop: 1 = this game is the AI companion");
	s_pPort = gEnv->pConsole->RegisterInt("coop_agent_port", 47810, 0, "Crysis Coop: the AI companion's port for AI agents (127.0.0.1)");
	s_pJoin = gEnv->pConsole->RegisterInt("coop_agent_join", 0, 0, "Crysis Coop: the AI companion joins the host's game at 127.0.0.1:<this port>");
	s_pFps = gEnv->pConsole->RegisterInt("coop_agent_fps", 20, 0, "Crysis Coop: the AI companion's game runs at most this many frames a second");
	s_pParent = gEnv->pConsole->RegisterInt("coop_agent_parent", 0, 0, "Crysis Coop: the host's process; the AI companion's game ends with it");
	s_pName = gEnv->pConsole->RegisterString("coop_agent_name", "Companion", 0, "Crysis Coop: the AI companion's player name");
	PatchPause();
	// this game's own settings: a server sends its console variables to every
	// client that connects, and the companion stopped being one when it
	// joined (the host's coop_agent is 0)
	s_pFrameLog = gEnv->pConsole->RegisterInt("coop_test_framelog", 0, 0,
		"Crysis Coop testing: 1 = this game's frames a second in the log every 5 s, also while it loads or joins a game");
	s_pNoCover = gEnv->pConsole->RegisterInt("coop_test_nocover", 0, 0,
		"Crysis Coop testing: 1 = the AI companion asks the host's game for no cover (where it is, or none)");
	ICVar* own[] = { s_pCompanion, s_pAgent, s_pPort, s_pJoin, s_pFps, s_pParent, s_pName, s_pFrameLog, s_pNoCover };
	for (int i = 0; i < (int)(sizeof(own) / sizeof(own[0])); ++i)
		own[i]->SetFlags(own[i]->GetFlags() | VF_NOT_NET_SYNCED);
	// the companion's game never takes the mouse (the host's value is 0)
	if (ICVar* pFree = gEnv->pConsole->GetCVar("coop_test_free_cursor"))
		pFree->SetFlags(pFree->GetFlags() | VF_NOT_NET_SYNCED);
	gEnv->pConsole->AddCommand("coop_test_arms", CmdTestArms, 0,
		"Crysis Coop testing: coop_test_arms logs the LAW's rockets and the C4 this game's player carries");
	gEnv->pConsole->AddCommand("coop_test_take", CmdTestTake, 0,
		"Crysis Coop testing: coop_test_take <player> <item class> removes his one (server)");
	gEnv->pConsole->AddCommand("coop_test_give", CmdTestGive, 0,
		"Crysis Coop testing: coop_test_give <player> <item class> gives him one, as a pickup (server)");
	gEnv->pConsole->AddCommand("coop_test_ammo", CmdTestAmmo, 0,
		"Crysis Coop testing: coop_test_ammo <player> <ammo class> <count> sets what he carries of it (server)");
	gEnv->pConsole->AddCommand("coop_test_sounds", CmdTestSounds, 0, "Crysis Coop testing: coop_test_sounds [radius]: the sounds playing on entities near this game's player (looping ones marked)");
	gEnv->pConsole->AddCommand("coop_test_vehicles", CmdTestVehicles, 0, "Crysis Coop testing: coop_test_vehicles [all] logs the vehicles near the host's player (all: everywhere), their seats and engines");
	gEnv->pConsole->AddCommand("coop_test_silencer", CmdTestSilencer, 0, "Crysis Coop testing: coop_test_silencer <player> [0]: a silencer on (off) his weapon (server)");
	gEnv->pConsole->AddCommand("coop_test_deactivate", CmdTestDeactivate, 0, "Crysis Coop testing: coop_test_deactivate: this game's window stops being the active one, as when its player goes to another window");
	gEnv->pConsole->AddCommand("coop_test_onehand", CmdTestOneHand, 0, "Crysis Coop testing: coop_test_onehand <player> [grab]: his weapon in the one-hand pose, or (grab) his left hand held up (this game)");
	gEnv->pConsole->AddCommand("coop_test_anim", CmdTestAnim, 0, "Crysis Coop testing: coop_test_anim <player>: logs his animation graph inputs as this game plays them");
	gEnv->pConsole->RegisterInt("coop_test_gun_awake", 1, VF_NOT_NET_SYNCED, "Crysis Coop testing: 0 = the companion at a vehicle's gun does not tell the vehicle to update every frame (default 1)");
	// (in the sights the game took a shot's direction from the system camera
	// (zoom sway), which the companion's game without a renderer never moves:
	// its shots went 27-52 degrees off; PlayerMovementController uses its own
	// view for it now)
	gEnv->pConsole->RegisterInt("coop_agent_zoom", 1, VF_NOT_NET_SYNCED, "Crysis Coop: 1 = the AI companion puts its weapon's sights up when it fights up from cover at a target over 10 m off (0: never)");
	gEnv->pConsole->RegisterInt("coop_test_turret_hold", 0, VF_NOT_NET_SYNCED, "Crysis Coop testing: 1 = the companion's game keeps CryAction's world hold of a turret's yaw it guns (it spun the gun once the car turned) and no turn against the car's");
	gEnv->pConsole->RegisterInt("coop_test_guntrace", 0, VF_NOT_NET_SYNCED, "Crysis Coop testing: 1 = the companion at a vehicle's gun logs each frame what it told the turret and how the view moved");
	gEnv->pConsole->RegisterInt("coop_test_vehicle_force", 1, VF_NOT_NET_SYNCED, "Crysis Coop testing: 0 = the companion's game leaves the update of the vehicle it rides in to the engine (seen or near only; default 1)");
	gEnv->pConsole->RegisterInt("coop_test_bot_stance", 0, VF_NOT_NET_SYNCED, "Crysis Coop testing: the AI companion keeps crouched (1) or lying (2) whatever it thinks (default 0: as it thinks)");
	gEnv->pConsole->AddCommand("coop_test_view", CmdTestView, 0, "Crysis Coop testing: coop_test_view yaw [pitch]: this game's player looks that way (radians)");
	gEnv->pConsole->AddCommand("coop_test_key", CmdTestKey, 0, "Crysis Coop testing: coop_test_key <action> <1|0>: this game's player presses (lets go of) a key's action");
	gEnv->pConsole->AddCommand("coop_test_cam", CmdTestCam, 0, "Crysis Coop testing: coop_test_cam logs this game's camera, its view and the vehicle seat's view");
	gEnv->pConsole->AddCommand("coop_test_vehview", CmdTestVehView, 0, "Crysis Coop testing: coop_test_vehview: the vehicle seat's next view for this game's player");
	gEnv->pConsole->AddCommand("coop_test_grid", CmdTestGrid, 0, "Crysis Coop testing: coop_test_grid [x y z] [radius] [to x y z]: the squares the companion finds its way round on, and the way to a place");
	gEnv->pConsole->AddCommand("coop_test_findobj", CmdTestFindObj, 0, "Crysis Coop testing: coop_test_findobj [x y z] [radius] [filter]: physical things near a place, their model, parts and breakable joints");
	gEnv->pConsole->RegisterInt("coop_test_laddertrace", 0, VF_NOT_NET_SYNCED, "Crysis Coop testing: 1 = each frame a player is on a ladder, steps off its top and 2 s after: where this game has him, his speed, the ladder flags");
	gEnv->pConsole->AddCommand("coop_test_ladders", CmdTestLadders, 0, "Crysis Coop testing: coop_test_ladders [x y z] [radius]: the ladders round a place as the AI companion finds them");
	gEnv->pConsole->AddCommand("coop_test_rays", CmdTestRays, 0, "Crysis Coop testing: coop_test_rays x1 y1 z1 x2 y2 z2: every hit of a ray between the points, its surface and pierceability");
	gEnv->pConsole->AddCommand("coop_test_cover", CmdTestCover, 0, "Crysis Coop testing: coop_test_cover <player> x y z <threat>[,<threat>] [old]: the host's cover for him as if he stood there (old: the rules before 2026-10-26)");
	gEnv->pConsole->AddCommand("coop_test_physvars", CmdTestPhysVars, 0, "Crysis Coop testing: coop_test_physvars [multiplayer|breakscale|playerscanbreak value]: the physics settings that decide breaking");
	gEnv->pConsole->AddCommand("coop_test_vehdamage", CmdTestVehDamage, 0, "Crysis Coop testing: coop_test_vehdamage [vehicle]: a vehicle's damage, whole and by component");
	gEnv->pConsole->AddCommand("coop_test_levelmodels", CmdTestLevelModels, 0, "Crysis Coop testing: coop_test_levelmodels: the level's own brush models found / default balls");
	gEnv->pConsole->RegisterInt("coop_test_shottrace", 0, 0, "Crysis Coop testing: log the players' shots from vehicle guns (where from, at what, what the line meets)");
	gEnv->pConsole->RegisterInt("coop_test_offhand_lose", 0, VF_NOT_NET_SYNCED, "Crysis Coop testing: 1 = on a client, the next pick-up with the left hand keeps the hand out 1.5 s more and logs the main hand's item (the test has the server remove it meanwhile; once)");
	gEnv->pConsole->AddCommand("coop_test_enter", CmdTestEnter, 0, "Crysis Coop testing: coop_test_enter <vehicle> <seat id>: the host's player gets in (server)");
	gEnv->pConsole->AddCommand("coop_test_vehinfo", CmdTestVehInfo, 0, "Crysis Coop testing: coop_test_vehinfo [m]: how this game updates the vehicles near its player");
	gEnv->pConsole->AddCommand("coop_test_path", CmdTestPath, 0,
		"Crysis Coop testing: coop_test_path <entity name> logs the AI navigation's way from the host's player to it (server)");
}

bool CoopAgent::IsCompanion()
{
	return s_pAgent && s_pAgent->GetIVal() != 0;
}

void CoopAgent::Update(float frameTime)
{
	if (!s_pAgent || !g_pGame)
		return;
	QueryPerformanceCounter(&s_frameStart);
	LogChannels();
	LogCvarChanges();
	if (IsCompanion())
	{
		UpdateCompanionGame();
		UpdateBridge();
		Think(frameTime);
		ApplyFire(LocalPlayer());
	}
	else
		UpdateHost();
}

void CoopAgent::EndFrame()
{
	LogFrames();
	if (!IsCompanion() || s_pFps->GetIVal() <= 0)
		return;
	// the frames it does not need are slept away (a light background game)
	static LARGE_INTEGER s_last = {};
	LARGE_INTEGER now, freq;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&freq);
	if (s_last.QuadPart)
	{
		const double spent = double(now.QuadPart - s_last.QuadPart) / double(freq.QuadPart);
		const double frame = 1.0 / s_pFps->GetIVal();
		if (spent < frame)
			Sleep((DWORD)((frame - spent) * 1000.0));
	}
	QueryPerformanceCounter(&s_last);
}

void CoopAgent::SteerInput(CPlayer* pPlayer, Ang3& deltaRotation, Vec3& deltaMovement, uint32& actions)
{
	if (!IsCompanion() || !pPlayer || !pPlayer->IsClient())
		return;
	const float frameTime = gEnv->pTimer->GetFrameTime();
	if (s_ctl.look)
	{
		float yaw, pitch;
		ViewAngles(pPlayer, yaw, pitch);
		const float step = s_ctl.turnRate * (frameTime > 0.001f ? frameTime : 0.001f);
		deltaRotation.z = clamp_tpl(Wrap(s_ctl.yaw - yaw), -step, step);
		deltaRotation.x = clamp_tpl(clamp_tpl(s_ctl.pitch, -1.2f, 1.2f) - pitch, -step, step);
		// (a turn goes to the server as a mouse turn does, CPlayerInput::OnAction
		// marks the input changed: without it the host's copy kept the old look
		// until a key press and its body did not turn to what it shot at)
		static ICVar* pLookNet = gEnv->pConsole->GetCVar("coop_agent_look_net");
		if (fabsf(deltaRotation.z) + fabsf(deltaRotation.x) > 0.0005f && (!pLookNet || pLookNet->GetIVal()))
			pPlayer->GetGameObject()->ChangedNetworkState(IPlayerInput::INPUT_ASPECT);
	}
	else
		deltaRotation.Set(0, 0, 0);
	// on a ladder or stepping off its top: ProcessMovementOnLadder takes only
	// the forward key (up) or the back key (down), whatever the view; a jump
	// lets go of it, crouch and prone are dropped there
	if (const SPlayerStats* pLadder = PlayerStats(pPlayer))
		if (pLadder->isOnLadder || pLadder->isExitingLadder)
		{
			const float climb = pLadder->isExitingLadder ? 0.0f : (float)s_ctl.ladder;
			deltaMovement.Set(0.0f, climb, 0.0f);
			if (climb != 0.0f)
				actions |= ACTION_MOVE;
			else
				actions &= ~ACTION_MOVE;
			actions &= ~(ACTION_SPRINT | ACTION_JUMP | ACTION_CROUCH | ACTION_PRONE | ACTION_LEANLEFT | ACTION_LEANRIGHT);
			s_ctl.jump = false;
			return;
		}
	if (s_ctl.moveDir.GetLengthSquared() > 0.01f)
	{
		float yaw, pitch;
		ViewAngles(pPlayer, yaw, pitch);
		const Vec3 forward(-sinf(yaw), cosf(yaw), 0);
		const Vec3 right(cosf(yaw), sinf(yaw), 0);
		deltaMovement.Set(s_ctl.moveDir.Dot(right), s_ctl.moveDir.Dot(forward), 0);
		deltaMovement.NormalizeSafe();
		// running in the suit's speed: straight ahead, as a player holds the keys
		// (the least to a side and the suit's speed gives nothing: NanoSuit's
		// sprint multiplier counts any strafe)
		if (s_ctl.sprint && !OldMove() && s_walk.facedFrame == s_walk.frame && s_walk.snapOk && deltaMovement.y > 0.0f && fabsf(deltaMovement.x) < 0.17f)
			if (CNanoSuit* pSuit = pPlayer->GetNanoSuit())
				if (pSuit->GetMode() == NANOMODE_SPEED)
					deltaMovement.Set(0, 1, 0);
		actions |= ACTION_MOVE;
	}
	else
	{
		deltaMovement.zero();
		actions &= ~ACTION_MOVE;
	}
	if (s_ctl.sprint)
		actions |= ACTION_SPRINT;
	else
		actions &= ~ACTION_SPRINT;
	// testing (coop_test_bot_stance): crouched or lying whatever it thinks
	static ICVar* pTestStance = gEnv->pConsole->GetCVar("coop_test_bot_stance");
	if (pTestStance && pTestStance->GetIVal())
	{
		s_ctl.crouch = pTestStance->GetIVal() == 1;
		s_ctl.prone = pTestStance->GetIVal() == 2;
	}
	// (lying down: no cover close by under fire, or the cover hides it only so;
	// crouched where its gun would be under water lying, it can fire so)
	const bool wet = s_ctl.prone && !s_ctl.crouch && GunWetLying(pPlayer->GetEntity()->GetWorldPos());
	if (wet && Now() - s_wetToldAt > 10.0f)
	{
		s_wetToldAt = Now();
		Event("would lie down in water: its gun under the surface, crouches");
	}
	if (s_ctl.crouch || wet)
		actions |= ACTION_CROUCH;
	else
		actions &= ~ACTION_CROUCH;
	if (s_ctl.prone && !s_ctl.crouch && !wet)
		actions |= ACTION_PRONE;
	else
		actions &= ~ACTION_PRONE;
	if (s_ctl.jump)
	{
		actions |= ACTION_JUMP;
		s_ctl.jump = false;
	}
	else
		actions &= ~ACTION_JUMP;
	// in water crouching is diving (about -1 m/s): it went down 14 m "hidden
	// crouching" and, nothing ever taking it up again, drowned (the user's game
	// of 2026-10-26). Never that; its head under the surface: up, as a player
	// holds the jump. (At the surface no jump: that would be a swim jump)
	if (pPlayer->IsSwimming() || pPlayer->ShouldSwim())
	{
		actions &= ~(ACTION_CROUCH | ACTION_PRONE);
		const Vec3 eyeAt = EyePos(pPlayer);
		const float water = gEnv->p3DEngine->GetWaterLevel(&eyeAt);
		// (a teammate down under the water, lower than it: the one dive it has a
		// reason for - down to him once over him; the up-press left it circling
		// at the surface "reviving", the review. For a breath's length: drowning
		// starts after 60 s)
		IActor* pBelow = s_bot.downedFor ? ActorOf(s_bot.downedFor) : 0;
		Vec3 bodyAt = pBelow ? pBelow->GetEntity()->GetWorldPos() : Vec3(ZERO);
		if (pBelow)
			CoopAgent::HostBodyPos(s_bot.downedFor, bodyAt);
		const Vec3 feetAt = pPlayer->GetEntity()->GetWorldPos();
		const SActorStats* pSwimStats = pPlayer->GetActorStats();
		const bool toBody = pBelow && IsDown(pBelow) && bodyAt.z < feetAt.z - 1.5f && (!pSwimStats || pSwimStats->headUnderWaterTimer < 40.0f);
		if (toBody)
		{
			if (Dist2D(bodyAt, feetAt) < 6.0f)
				actions |= ACTION_CROUCH;
		}
		else if (water > WATER_LEVEL_UNKNOWN && eyeAt.z < water - 0.1f)
			actions |= ACTION_JUMP;
	}
	// (held every frame: the player input lets go of a lean each frame)
	actions &= ~(ACTION_LEANLEFT | ACTION_LEANRIGHT);
	const int lean = Now() < s_bot.leanHoldUntil ? s_bot.leanHoldSide : s_ctl.lean;
	if (lean < 0)
		actions |= ACTION_LEANLEFT;
	else if (lean > 0)
		actions |= ACTION_LEANRIGHT;
}

void CoopAgent::OnChat(EntityId source, const char* text)
{
	if (!IsCompanion() || !text)
		return;
	SLine l = { ++s_chatN, Now(), NameOf(source), text };
	s_chat.push_back(l);
	while (s_chat.size() > 40)
		s_chat.pop_front();
}

namespace
{
	std::set<EntityId> s_agentPlayers;    // the server: players whose game asked as a companion's does
	// the server: what each companion's game was told of the vehicles (their
	// Wear in twentieths), when it is told all again (a full send each 10 s)
	struct SDamageTold { std::map<EntityId, int> sent; float allAt; SDamageTold(): allAt(0.0f) {} };
	std::map<EntityId, SDamageTold> s_damageTold;
}

namespace
{
	// the host: how near the vehicles are to blowing up (Wear) and which are
	// destroyed, to each companion's game (OnPath op 5 and 3) - a client never
	// learns of a vehicle's damage, of its destruction late or never. Only to
	// a companion's game in the game (one still loading the level lost its
	// connection to messages piling up, 2026-10-22); a change of a twentieth
	// at once, all again each 10 s and when it asks (op 8: after its join, a
	// load)
	void SendVehicleDamage()
	{
		static float s_lookAt = 0.0f;
		const float now = Now();
		CGameRules* pRules = g_pGame->GetGameRules();
		if (now < s_lookAt || !pRules || s_agentPlayers.empty())
			return;
		s_lookAt = now + 0.5f;
		for (std::set<EntityId>::const_iterator agent = s_agentPlayers.begin(); agent != s_agentPlayers.end(); ++agent)
		{
			CActor* pAgent = static_cast<CActor*>(ActorOf(*agent));
			const int channel = pAgent ? pAgent->GetChannelId() : 0;
			INetChannel* pChannel = channel ? g_pGame->GetIGameFramework()->GetNetChannel(channel) : 0;
			if (!pChannel || pChannel->IsLocal() || pChannel->GetContextViewState() < eCVS_InGame)
			{
				// (out of the game: told all again once in)
				s_damageTold.erase(*agent);
				continue;
			}
			if (s_damageTold.find(*agent) == s_damageTold.end())
				CryLogAlways("[CoopAgent] %s's game is in the game: told the vehicles' wear", pAgent->GetEntity()->GetName());
			SDamageTold& told = s_damageTold[*agent];
			const bool all = now >= told.allAt;
			if (all)
				told.allAt = now + 10.0f;
			IVehicleIteratorPtr pVehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
			while (IVehicle* pVehicle = pVehicles->Next())
			{
				const EntityId id = pVehicle->GetEntityId();
				string text;
				text.Format("%u", (unsigned)id);
				if (pVehicle->IsDestroyed())
				{
					// (destroyed: op 3, again in each full send)
					if (all)
						pRules->CoopSendSync(16, 3, id, pVehicle->GetEntity()->GetName(), text.c_str(), 0, 0.0f, channel);
					continue;
				}
				const float wear = Wear(pVehicle);
				// (rounded up: the checks are "over a half", "over nine tenths")
				const int twentieths = (int)ceilf(wear * 20.0f);
				std::map<EntityId, int>::const_iterator sent = told.sent.find(id);
				const int before = sent != told.sent.end() ? sent->second : 0;
				if (twentieths == before && !(all && twentieths > 0))
					continue;
				// (said when it passes a half and nine tenths)
				if ((before > 10) != (twentieths > 10) || (before > 18) != (twentieths > 18))
					CryLogAlways("[CoopAgent] told %s's game: %s is worn %.2f", pAgent->GetEntity()->GetName(), pVehicle->GetEntity()->GetName(), wear);
				told.sent[id] = twentieths;
				text.Format("%u %.6f", (unsigned)id, wear);
				pRules->CoopSendSync(16, 5, id, pVehicle->GetEntity()->GetName(), text.c_str(), 0, wear, channel);
			}
		}
	}
}

bool CoopAgent::IsAgentPlayer(EntityId id)
{
	if (s_agentPlayers.count(id))
		return true;
	IEntity* pEntity = gEnv->pEntitySystem->GetEntity(id);
	return pEntity && s_pName && s_pName->GetString()[0] && !strcmp(pEntity->GetName(), s_pName->GetString());
}

void CoopAgent::OnServerRequest(EntityId agent, int op, const char* name)
{
	s_agentPlayers.insert(agent);
	// its game forgot the vehicles (joined, a load): told all again at once
	if (op == 8)
	{
		s_damageTold.erase(agent);
		return;
	}
	CGameRules* pRules = g_pGame ? g_pGame->GetGameRules() : 0;
	IActor* pAgent = ActorOf(agent);
	if (!pRules || !pAgent || pAgent->GetHealth() <= 0)
		return;
	IVehicle* pMine = pAgent->GetLinkedVehicle();
	// where the companion is in its own game: far from here twice running,
	// it is put back here (everybody else sees it here, and here the use
	// key, the shots, the damage count)
	if (op == 7)
	{
		static std::map<EntityId, int> s_off, s_seat;
		Vec3 there;
		char vehicle[128] = "-";
		if (!name || sscanf(name, "%f %f %f %127s", &there.x, &there.y, &there.z, vehicle) < 3)
			return;
		const Vec3 here = pAgent->GetEntity()->GetWorldPos();
		// where the downed teammates lie here (a body falls its own way on
		// each computer: the companion goes to the one the revive counts at)
		IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = it->Next())
			if (pActor != pAgent && IsDown(pActor))
			{
				const Vec3 at = pActor->GetEntity()->GetWorldPos();
				pRules->CoopSendSync(16, 2, 0, pActor->GetEntity()->GetName(), string().Format("%.2f %.2f %.2f", at.x, at.y, at.z).c_str(), 0, 0.0f,
					static_cast<CActor*>(pAgent)->GetChannelId());
			}
		// seated here, walking in its own game (put into a seat it never saw
		// itself get into: after a load, from afar): out of the seat here, it
		// is where its own game has it
		const bool seatedThere = strcmp(vehicle, "-") != 0;
		int& seatTimes = s_seat[agent];
		if (pMine && !seatedThere)
		{
			if (++seatTimes >= 2)
			{
				seatTimes = 0;
				// (where it is, its own game tells this one as it walks on)
				if (IVehicleSeat* pSeat = pMine->GetSeatForPassenger(agent))
					pSeat->Exit(false, true);
				CryLogAlways("[CoopAgent] %s sat in %s here, walks at %.1f %.1f %.1f in its own game: out of the seat here", pAgent->GetEntity()->GetName(),
					pMine->GetEntity()->GetName(), there.x, there.y, there.z);
			}
			return;
		}
		seatTimes = 0;
		if (pMine || seatedThere)
			return;
		const float off = Dist2D(here, there);
		int& times = s_off[agent];
		if (off < 2.0f && fabsf(here.z - there.z) < 2.5f)
		{
			times = 0;
			return;
		}
		// only sunk here - the copy here fell through the ground, in its own
		// game it stands: the copy back up to where its own game has it, its
		// fall stopped and no landing counted, at once. It trusted this copy
		// once: put the companion 33 m under the graveyard, the stop of the
		// fall killed it, the body sank under the map (the user's game,
		// 2026-10-23)
		const float groundHere = gEnv->p3DEngine ? gEnv->p3DEngine->GetTerrainElevation(here.x, here.y) : here.z;
		if (off < 2.0f && here.z < there.z - 2.5f)
		{
			times = 0;
			CoopAgent::ShieldFall(agent, 2.0f);
			if (IPhysicalEntity* pPhys = pAgent->GetEntity()->GetPhysics())
			{
				pe_action_set_velocity still;
				still.v.zero();
				pPhys->Action(&still);
			}
			Matrix34 tm = pAgent->GetEntity()->GetWorldTM();
			tm.SetTranslation(there);
			pAgent->GetEntity()->SetWorldTM(tm);
			CryLogAlways("[CoopAgent] %s sank %.1f m here (z %.1f, the ground %.1f), stands at z %.1f in its own game: put back up here", pAgent->GetEntity()->GetName(),
				there.z - here.z, here.z, groundHere, there.z);
			return;
		}
		if (++times < 2)
			return;
		times = 0;
		// (never put under the map: under the terrain with nothing to stand on
		// - a mine's tunnel under the terrain has its floor)
		ray_hit floor;
		IPhysicalEntity* pSelf = pAgent->GetEntity()->GetPhysics();
		if (here.z < groundHere - 1.0f && !gEnv->pPhysicalWorld->RayWorldIntersection(here + Vec3(0, 0, 0.5f), Vec3(0, 0, -3.0f), ent_static | ent_terrain,
			rwi_stop_at_pierceable | rwi_colltype_any, &floor, 1, &pSelf, pSelf ? 1 : 0))
		{
			CryLogAlways("[CoopAgent] %s is %.1f m under the ground here (z %.1f): not put back here, at %.1f %.1f %.1f in its own game", pAgent->GetEntity()->GetName(),
				groundHere - here.z, here.z, there.x, there.y, there.z);
			return;
		}
		pRules->MovePlayer(static_cast<CActor*>(pAgent), here, pAgent->GetEntity()->GetWorldAngles());
		CryLogAlways("[CoopAgent] %s was %.1f m off in its own game (%.1f up or down; at %.1f %.1f %.1f, here %.1f %.1f %.1f): put back here",
			pAgent->GetEntity()->GetName(), off, there.z - here.z, there.x, there.y, there.z, here.x, here.y, here.z);
		return;
	}
	if (op == 2)
	{
		if (IVehicleSeat* pSeat = pMine ? pMine->GetSeatForPassenger(agent) : 0)
		{
			pSeat->Exit(true, true);
			CryLogAlways("[CoopAgent] %s gets out of %s", pAgent->GetEntity()->GetName(), pMine->GetEntity()->GetName());
		}
		return;
	}
	// out of the world in its own game: by the host (by his vehicle: he may be
	// driving, it cannot wait for a stop), else where it last stood
	if (op == 9)
	{
		if (pMine)
			return;
		Vec3 at(ZERO);
		string by;
		IActor* pHost = g_pGame->GetIGameFramework()->GetClientActor();
		if (pHost && pHost != pAgent)
		{
			IVehicle* pHostVehicle = pHost->GetLinkedVehicle();
			IEntity* pBy = pHostVehicle ? pHostVehicle->GetEntity() : pHost->GetEntity();
			if (SpotBeside(pAgent, pBy, OutOf(pBy, pHostVehicle != 0), at))
				by = pBy->GetName();
		}
		Vec3 safe(ZERO);
		if (at.IsZero() && name && sscanf(name, "%f %f %f", &safe.x, &safe.y, &safe.z) == 3 && !safe.IsZero())
		{
			at = safe;
			by = "where it last stood";
		}
		if (at.IsZero())
		{
			CryLogAlways("[CoopAgent] %s is out of the world, no place to put it", pAgent->GetEntity()->GetName());
			return;
		}
		CoopAgent::ShieldFall(agent, 3.0f);
		if (IPhysicalEntity* pPhys = pAgent->GetEntity()->GetPhysics())
		{
			pe_action_set_velocity still;
			still.v.zero();
			pPhys->Action(&still);
		}
		pRules->MovePlayer(static_cast<CActor*>(pAgent), at, pAgent->GetEntity()->GetWorldAngles());
		CryLogAlways("[CoopAgent] %s fell out of the world: put back at %.1f %.1f %.1f (%s)", pAgent->GetEntity()->GetName(), at.x, at.y, at.z, by.c_str());
		return;
	}
	IVehicle* pVehicle = 0;
	IActor* pLeader = 0;
	if (op == 3)
	{
		IEntity* pEntity = name ? gEnv->pEntitySystem->FindEntityByName(name) : 0;
		pVehicle = pEntity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(pEntity->GetId()) : 0;
	}
	else if (op == 1)
	{
		pLeader = ActorByName(name);
		pVehicle = pLeader ? pLeader->GetLinkedVehicle() : 0;
	}
	if (pVehicle && CrewOf(pVehicle))
		s_gunAskAt = Now();
	// (in the host's own vehicle with the story's gun, but not at the gun: seated
	// before it could be told apart from a friend - to the gun)
	if (pVehicle && pVehicle == pMine && CrewOf(pVehicle) && !pVehicle->IsDestroyed())
	{
		IVehicleSeat* pNow = pMine->GetSeatForPassenger(agent);
		if (pNow && !(pNow->IsGunner() && !pNow->IsDriver()))
		{
			RetireCrew(pVehicle);
			IVehicleSeat* pGun = FreeSeat(pVehicle);
			if (pGun && pGun->IsGunner() && !pGun->IsDriver())
			{
				pNow->Exit(false, true);
				s_enters.push_back(SPendingEnter(agent, pVehicle->GetEntityId(), Now() + 0.3f));
				CryLogAlways("[CoopAgent] %s moves to the gun of %s", pAgent->GetEntity()->GetName(), pVehicle->GetEntity()->GetName());
			}
		}
		return;
	}
	if (pVehicle && pVehicle != pMine && !pVehicle->IsDestroyed())
	{
		// (the host's own vehicle, a story soldier at its gun: that seat is the
		// companion's. A VTOL always flies: no waiting for a stop, the distance
		// in three dimensions, and no fall counted beside it)
		const bool crewed = CrewOf(pVehicle) != 0;
		const bool retired = crewed && RetireCrew(pVehicle);
		if (IVehicleSeat* pSeat = FreeSeat(pVehicle))
		{
			if (pMine)
				if (IVehicleSeat* pOld = pMine->GetSeatForPassenger(agent))
					pOld->Exit(false, true);
			const Vec3 at = pVehicle->GetEntity()->GetWorldPos();
			const Vec3 from = pAgent->GetEntity()->GetWorldPos();
			if ((crewed ? from.GetDistance(at) : Dist2D(from, at)) > 6.0f)
			{
				// from afar (the vehicle drove off): its body was put into the
				// vehicle's own, which threw the vehicle (the driver's camera
				// stuck or flew off). Next to it first, and in a moment later,
				// and not while it drives fast
				pe_status_dynamics dyn;
				IPhysicalEntity* pPhys = pVehicle->GetEntity()->GetPhysics();
				if (!crewed && pPhys && pPhys->GetStatus(&dyn) && dyn.v.GetLength() > 3.0f)
					return;
				if (crewed)
					CoopAgent::ShieldFall(agent, 2.0f);
				PutNextToVehicle(pAgent, pVehicle);
				s_enters.push_back(SPendingEnter(agent, pVehicle->GetEntityId(), Now() + 0.5f));
				CryLogAlways("[CoopAgent] %s put next to %s, gets in a moment later", pAgent->GetEntity()->GetName(), pVehicle->GetEntity()->GetName());
				return;
			}
			// (the soldier just got out: a moment for its game to see that)
			if (retired)
			{
				s_enters.push_back(SPendingEnter(agent, pVehicle->GetEntityId(), Now() + 0.5f));
				return;
			}
			const bool in = pSeat->Enter(agent, false);
			CryLogAlways("[CoopAgent] %s %s %s", pAgent->GetEntity()->GetName(), in ? "gets into" : "could not get into", pVehicle->GetEntity()->GetName());
		}
		else
		{
			// no seat for it, far behind: next to the vehicle when it stops (it
			// walked after a full tank from under the map; nothing else moves it
			// while the host sits in one)
			pe_status_dynamics dyn;
			IPhysicalEntity* pPhys = pVehicle->GetEntity()->GetPhysics();
			const bool slow = !pPhys || !pPhys->GetStatus(&dyn) || dyn.v.GetLength() <= 3.0f;
			Vec3 spot;
			if (slow && Dist2D(pAgent->GetEntity()->GetWorldPos(), pVehicle->GetEntity()->GetWorldPos()) > 30.0f
				&& SpotBeside(pAgent, pVehicle->GetEntity(), OutOf(pVehicle->GetEntity(), true), spot))
			{
				pRules->MovePlayer(static_cast<CActor*>(pAgent), spot, pAgent->GetEntity()->GetWorldAngles());
				CryLogAlways("[CoopAgent] %s put next to %s (no seat free in it)", pAgent->GetEntity()->GetName(), pVehicle->GetEntity()->GetName());
			}
		}
		return;
	}
	// a way for it to walk: around what is in the way (the AI navigation of
	// the host's game; the companion's own game has none), sent back to it
	if (op == 5 && !pMine && name)
	{
		Vec3 goal;
		if (sscanf(name, "%f %f %f", &goal.x, &goal.y, &goal.z) != 3)
			return;
		std::vector<Vec3> path;
		const Vec3 from = pAgent->GetEntity()->GetWorldPos();
		string text;
		if (FindPath(from, goal, path))
		{
			for (size_t i = 0; i < path.size() && i < 20; ++i)
				text += string().Format("%s%.1f %.1f %.1f", i ? ";" : "", path[i].x, path[i].y, path[i].z);
		}
		CryLogAlways("[CoopAgent] a way for %s: %d points over %.0f m%s%s%s", pAgent->GetEntity()->GetName(), (int)path.size(),
			from.GetDistance(goal), s_steepLeftOut > 0 ? string().Format(" (%d links up a slope too steep left out)", s_steepLeftOut).c_str()
			: s_steepLeftOut == -1 ? " (only up a slope too steep to walk)" : s_steepLeftOut == -2 ? " (the search without slopes cut off: with them)" : "",
			text.empty() ? " (none found: it goes straight)" : ": ", text.c_str());
		pRules->CoopSendSync(16, 0, 0, name, text.c_str(), 0, 0.0f, static_cast<CActor*>(pAgent)->GetChannelId());
		return;
	}
	// cover from an enemy for it: a place close by out of the enemy's sight,
	// with the way there
	if (op == 6 && !pMine && name)
	{
		// (the names: "A,B|C,D@x,y,z,r": the cover hides it from A and B,
		// who hit it a moment ago; C and D only count; none farther than r
		// from x y z. No "|": the first one alone, as before)
		std::vector<IActor*> threats;
		string names = name;
		Vec3 tether(ZERO);
		float tetherRadius = 0.0f;
		const size_t atSign = names.find('@');
		if (atSign != string::npos)
		{
			if (sscanf(names.c_str() + atSign + 1, "%f,%f,%f,%f", &tether.x, &tether.y, &tether.z, &tetherRadius) != 4)
				tetherRadius = 0.0f;
			names = names.substr(0, atSign);
		}
		// (the covers it gave up: "!x,y,z;x,y,z")
		std::vector<Vec3> avoid;
		const size_t bang = names.find('!');
		if (bang != string::npos)
		{
			for (const char* q = names.c_str() + bang + 1; q && *q; )
			{
				Vec3 v;
				if (sscanf(q, "%f,%f,%f", &v.x, &v.y, &v.z) == 3)
					avoid.push_back(v);
				q = strchr(q, ';');
				if (q)
					++q;
			}
			names = names.substr(0, bang);
		}
		int hard = -1;
		for (int start = 0; start <= (int)names.length(); )
		{
			int end = start;
			while (end < (int)names.length() && names[end] != ',' && names[end] != '|')
				++end;
			if (end > start)
				if (IActor* p = ActorByName(names.substr(start, end - start).c_str()))
					if (std::find(threats.begin(), threats.end(), p) == threats.end())
						threats.push_back(p);
			if (end < (int)names.length() && names[end] == '|')
				hard = (int)threats.size();
			start = end + 1;
		}
		std::vector<Vec3> path;
		Vec3 cover(ZERO);
		int peek = 3;
		bool prone = false;
		string text, goal;
		if (!threats.empty() && FindCover(pAgent, threats, hard < 1 ? 1 : hard, tether, tetherRadius, avoid, path, cover, peek, prone))
			for (size_t i = 0; i < path.size() && i < 20; ++i)
				text += string().Format("%s%.1f %.1f %.1f", i ? ";" : "", path[i].x, path[i].y, path[i].z);
		goal.Format("%.1f %.1f %.1f %d %d", cover.x, cover.y, cover.z, peek, prone ? 1 : 0);
		static const char* const s_peeks[] = { "standing up", "leaning left", "leaning right", "no shot from there" };
		CryLogAlways("[CoopAgent] cover for %s from %s: %s", pAgent->GetEntity()->GetName(), name,
			text.empty() ? "none found" : string().Format("%.0f m away at %.1f %.1f %.1f, %d points, fights %s%s", cover.GetDistance(pAgent->GetEntity()->GetWorldPos()),
				cover.x, cover.y, cover.z, (int)path.size(), s_peeks[peek], prone ? ", lying down" : "").c_str());
		pRules->CoopSendSync(16, 1, 0, goal.c_str(), text.c_str(), 0, 0.0f, static_cast<CActor*>(pAgent)->GetChannelId());
		return;
	}
	// next to a downed teammate whom it could not revive for long: the host's
	// game had it a few metres off, behind something not there in its own game
	if (op == 4 && !pMine)
	{
		IActor* pDowned = ActorByName(name);
		if (pDowned && pDowned->GetHealth() <= 0)
		{
			const Vec3 body = pDowned->GetEntity()->GetWorldPos();
			Vec3 from = pAgent->GetEntity()->GetWorldPos() - body;
			from.z = 0;
			const Vec3 at = body + from.GetNormalizedSafe(Vec3(1, 0, 0)) * 1.2f + Vec3(0, 0, 0.5f);
			const Vec3 look = body - at;
			pRules->MovePlayer(static_cast<CActor*>(pAgent), at, Ang3(0, 0, atan2f(-look.x, look.y)));
			CryLogAlways("[CoopAgent] %s put next to %s, who is down", pAgent->GetEntity()->GetName(), pDowned->GetEntity()->GetName());
		}
		return;
	}
	if (op == 1 && pLeader && !pMine && pLeader->GetHealth() > 0)
	{
		// next to the leader, a little behind
		const Matrix34& tm = pLeader->GetEntity()->GetWorldTM();
		const Vec3 back = -tm.GetColumn1().GetNormalizedSafe(Vec3(0, 1, 0));
		Vec3 at = tm.GetTranslation() + back * 2.0f + tm.GetColumn0().GetNormalizedSafe(Vec3(1, 0, 0)) * 1.0f;
		at.z = tm.GetTranslation().z + 0.5f;
		pRules->MovePlayer(static_cast<CActor*>(pAgent), at, pLeader->GetEntity()->GetWorldAngles());
		CryLogAlways("[CoopAgent] %s caught up with %s", pAgent->GetEntity()->GetName(), pLeader->GetEntity()->GetName());
	}
}

void CoopAgent::OnExplosion(EntityId shooterId, EntityId weaponId, const Vec3& pos)
{
	if (!IsCompanion())
		return;
	// (its own rocket's or charge's, not a vehicle's that blew up)
	CPlayer* pMe = LocalPlayer();
	if (!pMe || shooterId != pMe->GetEntityId() || g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(weaponId))
		return;
	SOwnBlast b = { pos, Now() };
	s_ownBlasts.push_back(b);
	while (s_ownBlasts.size() > 32)
		s_ownBlasts.pop_front();
}

void CoopAgent::OnHitIndicator(bool explosion)
{
	// (the one it aimed at a moment ago: up in its cover it shoots the one who
	// hits it there, not always the one picked, the review)
	const EntityId on = !explosion && !OldTactics() && s_aimedAt && Now() - s_aimedAtTime < 1.0f ? s_aimedAt : s_bot.enemy;
	if (!IsCompanion() || !on)
		return;
	SMyHits& h = s_myHits[on];
	if (Now() - h.last > 15.0f)
		h.n = 0;
	++h.n;
	h.last = Now();
	++s_bot.hitsConfirmed;
}

void CoopAgent::OnDamaged(EntityId shooterId, EntityId weaponId)
{
	if (!IsCompanion())
		return;
	CPlayer* pMe = LocalPlayer();
	IEntity* pShooter = gEnv->pEntitySystem->GetEntity(shooterId);
	if (!pMe || !pShooter || shooterId == pMe->GetEntityId())
		return;
	const float now = Now();
	SThreat& t = s_threats[shooterId];
	if (now - t.last > 20.0f)
	{
		t.first = now;
		t.hits = 0;
	}
	t.last = now;
	++t.hits;
	t.pos = pShooter->GetWorldPos();
	{
		IItem* pRound = weaponId ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(weaponId) : 0;
		if (pRound && pRound->GetIWeapon() && pRound->GetEntity()->GetClass() != CItem::sOffHandClass)
			t.gunAt = now;
	}
	s_bot.hitAt = now;
	s_hitTimes.push_back(now);
	while (!s_hitTimes.empty() && now - s_hitTimes.front() > 8.0f)
		s_hitTimes.erase(s_hitTimes.begin());
	const Vec3 pos = pMe->GetEntity()->GetWorldPos();
	const bool inCover = s_bot.haveCover && Dist2D(s_bot.cover, pos) < 1.5f;
	IEntity* pWeapon = gEnv->pEntitySystem->GetEntity(weaponId);
	// (a truck's machine gun takes 70 energy a hit: the armor gone in three)
	if (pWeapon)
	{
		const char* cls = pWeapon->GetClass()->GetName();
		// (one shooting from a vehicle, or a heavy weapon by name: an energy
		// drop says nothing, one rifle hit takes 49 of it; the helicopter's,
		// the tank's and the APC's guns have names of their own)
		IActor* pShooterActor = ActorOf(shooterId);
		// (a mounted gun on the ground, "ShiTen", is not: fleeing its nest
		// gave up every such fight, it fights it from cover instead)
		if ((pShooterActor && pShooterActor->GetLinkedVehicle()) || !strnicmp(cls, "Vehicle", 7) || strstr(cls, "Cannon")
			|| strstr(cls, "TACGun") || strstr(cls, "AlienMount") || strstr(cls, "Coaxial") || strstr(cls, "50Cal") || strstr(cls, "Hellfire")
			|| strstr(cls, "RocketLauncher") || !stricmp(cls, "Hurricane") || !stricmp(cls, "LAW") || !stricmp(cls, "GaussRifle"))
			s_bot.heavyHitAt = now;
	}
	// (down in its cover a while, hit by one its rays say does not see it
	// there: what hides it stops nothing of his - whatever the rays make of
	// it, Survive leaves it at the second such hit)
	if (inCover && s_bot.coverReachedAt >= 0.0f && now - s_bot.coverReachedAt > 0.7f && now - s_bot.heavyHitAt > 1.0f)
		if (IActor* pBy = ActorOf(shooterId))
		{
			std::vector<IActor*> him(1, pBy);
			// (not the host's grenade, not a teammate's stray round; a round of
			// a gun, not a grenade's blast round the cover)
			IItem* pGun = weaponId ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(weaponId) : 0;
			if (pBy->GetHealth() > 0 && Hostile(pBy) && pGun && pGun->GetIWeapon() && pGun->GetEntity()->GetClass() != CItem::sOffHandClass
				&& HiddenFrom(pMe, pos, EyePos(pMe).z - pos.z, him))
			{
				s_shotThrough = now - s_shotThroughAt < 4.0f ? s_shotThrough + 1 : 1;
				s_shotThroughAt = now;
			}
		}
	// (what its game makes of him: no AI state here, by his name only, hidden here)
	string here;
	if (IActor* pBy = ActorOf(shooterId))
		if (!pBy->IsPlayer())
		{
			const int how = CoopAI::MirroredAIHow(shooterId);
			if (pShooter->IsHidden())
				here = " - hidden here";
			else if (how == 2)
				here = Hostile(pBy) ? " - no AI state for him here, an enemy by his shots" : " - no AI state for him here";
			else if (how == 1)
				here = " - his AI state by his name";
			if (!Hostile(pBy))
				here += here.empty() ? " - no enemy here" : ", no enemy here";
		}
	CryLogAlways("[CoopAgent] shot by %s (%s, %.0f m, %s, health %d, energy %.0f)%s", pShooter->GetName(), pWeapon ? pWeapon->GetClass()->GetName() : "-",
		pos.GetDistance(t.pos), s_bot.retreating ? (inCover ? "falling back, in its cover" : "falling back") : inCover ? (s_bot.peekUp ? "peeking" : "hidden") : s_bot.reviveSince >= 0.0f ? "reviving" : "open",
		pMe->GetHealth(), pMe->GetNanoSuit() ? pMe->GetNanoSuit()->GetSuitEnergy() : 0.0f, here.c_str());
	// (forget those long gone quiet)
	for (std::map<EntityId, SThreat>::iterator it = s_threats.begin(); it != s_threats.end(); )
		if (now - it->second.last > 30.0f)
			s_threats.erase(it++);
		else
			++it;
}

void CoopAgent::OnPath(int op, const char* goal, const char* text)
{
	if (!IsCompanion())
		return;
	if (op == 4)
	{
		// the host's game loaded a checkpoint with it in the game: vehicles
		// destroyed since stand again, a job and a charge of then are gone
		s_blownUp.clear();
		s_rocketsIn.clear();
		s_objVehicle.clear();
		s_heavyNoLine.clear();
		s_playerVehicles.clear();
		s_heavy.plantedOn = 0;
		s_heavy.phase = 0;
		s_heavy.told = false;
		s_heavy.nextAt = Now() + 3.0f;
		s_badCovers.clear();
		s_hostDamage.clear();
		AskVehicleDamage();
		CryLogAlways("[CoopAgent] the host loaded a checkpoint: what it knew of the vehicles is forgotten");
		return;
	}
	if (op == 5)
	{
		// the host's game: how near a vehicle is to blowing up (Wear; said when
		// it passes a half and nine tenths: its checks)
		unsigned int hostId = 0;
		float damage = 0.0f;
		const EntityId id = text && sscanf(text, "%u %f", &hostId, &damage) == 2 ? MirrorId((EntityId)hostId, goal) : 0;
		if (id)
		{
			std::map<EntityId, float>::const_iterator known = s_hostDamage.find(id);
			const float before = known != s_hostDamage.end() ? known->second : 0.0f;
			s_hostDamage[id] = damage;
			if ((before > 0.5f) != (damage > 0.5f) || (before > 0.9f) != (damage > 0.9f))
			{
				IVehicle* pVehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(id);
				CryLogAlways("[CoopAgent] %s is damaged %.2f (the host's game; its own game has %.2f)", NameOf(id), damage,
					pVehicle ? Wear(pVehicle) : -1.0f);
			}
		}
		return;
	}
	if (op == 3)
	{
		// the host's game: that vehicle is destroyed
		const EntityId id = text ? MirrorId((EntityId)strtoul(text, 0, 10), goal) : 0;
		if (id && s_blownUp.find(id) == s_blownUp.end())
		{
			s_blownUp[id] = Now();
			CryLogAlways("[CoopAgent] %s is destroyed (the host's game)", goal && *goal ? goal : NameOf(id));
		}
		return;
	}
	if (op == 2)
	{
		// where a downed teammate lies in the host's game
		SHostBody b;
		if (goal && text && sscanf(text, "%f %f %f", &b.pos.x, &b.pos.y, &b.pos.z) == 3)
		{
			b.at = Now();
			s_hostBodies[goal] = b;
		}
		return;
	}
	std::vector<Vec3>& path = s_bot.path;
	// (along the leader's trail to there: the host's way led nowhere)
	{
		Vec3 trailFor(ZERO);
		if (op == 0 && goal && sscanf(goal, "%f %f %f", &trailFor.x, &trailFor.y, &trailFor.z) == 3 && OnTrail(trailFor))
			return;
	}
	path.clear();
	for (const char* p = text; p && *p; )
	{
		Vec3 v;
		if (sscanf(p, "%f %f %f", &v.x, &v.y, &v.z) == 3)
			path.push_back(v);
		p = strchr(p, ';');
		if (p)
			++p;
	}
	Vec3 g(ZERO);
	if (goal && sscanf(goal, "%f %f %f", &g.x, &g.y, &g.z) == 3)
		s_bot.pathGoal = g;
	s_bot.pathAt = Now();
	s_bot.waitWayUntil = 0.0f;
	// (where the host's way ends: one that walks up to the leader is a walk,
	// UpStep - the follow uses the way's points up as it goes)
	if (op == 0 && path.size() >= 2)
	{
		s_up.wayGoal = g;
		s_up.wayEnd = path[path.size() - 2];
		s_up.wayAt = Now();
	}
	// (no way there in the host's navigation either: its own squares' best)
	if (op == 0 && path.empty())
	{
		s_bot.pathNoneAt = Now();
		s_bot.pathNoneGoal = g;
	}
	if (op == 1)
	{
		// cover: where it falls back to (none found: away, as it can), and
		// how it fights from there
		s_bot.haveCover = !path.empty();
		// (no room for its body there in its own game - inside a car, a
		// wall: not taken, another one)
		if (s_bot.haveCover)
			if (CPlayer* pMe = LocalPlayer())
			{
				std::vector<IPhysicalEntity*> skip;
				if (IPhysicalEntity* pSelf = pMe->GetEntity()->GetPhysics())
					skip.push_back(pSelf);
				IPhysicalEntity** list = 0;
				const int count = gEnv->pPhysicalWorld->GetEntitiesInBox(g - Vec3(2.0f, 2.0f, 2.0f), g + Vec3(2.0f, 2.0f, 3.0f), list, ent_rigid | ent_sleeping_rigid);
				for (int i = 0; i < count; ++i)
					if (!Heavy(list[i]) || list[i]->GetType() == PE_ARTICULATED)
						skip.push_back(list[i]);
				for (int b = 0; b < 2 && s_bot.haveCover; ++b)
				{
					primitives::sphere ball;
					ball.center = g + Vec3(0, 0, b ? 1.15f : 0.65f);
					// (smaller than the host's: the goal comes rounded to 0.1 m)
					ball.r = 0.18f;
					if (gEnv->pPhysicalWorld->PrimitiveWorldIntersection(ball.type, &ball, Vec3(ZERO), ent_static | ent_rigid | ent_sleeping_rigid, 0, 0,
						WALK_GEOM, 0, 0, 0, skip.empty() ? 0 : &skip[0], (int)skip.size()) > 0.0f)
					{
						CryLogAlways("[CoopAgent] the cover offered at %.1f %.1f %.1f has no room for it in its own game: not taken", g.x, g.y, g.z);
						BadCover(g);
						s_bot.haveCover = false;
						s_bot.coverAskAt = Now() + 1.0f;
					}
				}
			}
		if (s_bot.haveCover)
		{
			int peek = 3, prone = 0;
			Vec3 at;
			const int got = goal ? sscanf(goal, "%f %f %f %d %d", &at.x, &at.y, &at.z, &peek, &prone) : 0;
			s_bot.coverPeek = got >= 4 ? peek : 0;
			s_bot.coverProne = got >= 5 && prone != 0 && !GunWetLying(g);
			s_bot.coverReachedAt = -1.0f;
			s_bot.proneUntil = 0.0f;
			s_bot.coverBest = 1e9f;
			s_bot.coverBestAt = Now();
			s_bot.cover = g;
			s_bot.coverAt = Now();
			s_shotThrough = 0;
			s_bot.peekUp = false;
			s_bot.peekSince = Now();
			s_bot.peekSide = s_bot.coverPeek == 2 ? 1 : -1;
			// (asked in the open, not shot at: one it can not shoot from takes
			// it out of the fight for nothing)
			if (s_bot.coverOpenAsk && s_bot.coverPeek == 3)
			{
				s_bot.haveCover = false;
				s_bot.coverAskAt = Now() + 6.0f;
			}
		}
	}
	if (!path.empty())
		CoopAI::Trace("AGENT way: %d points to %s", (int)path.size(), goal ? goal : "");
}

// the server: no fall damage for a player for a moment, see CoopAgent.h
namespace
{
	std::map<EntityId, float> s_fallShield;
}

void CoopAgent::ShieldFall(EntityId player, float seconds)
{
	s_fallShield[player] = gEnv->pTimer->GetCurrTime() + seconds;
}

bool CoopAgent::FallShielded(EntityId player)
{
	std::map<EntityId, float>::iterator it = s_fallShield.find(player);
	return it != s_fallShield.end() && gEnv->pTimer->GetCurrTime() < it->second;
}

bool CoopAgent::HostBodyPos(EntityId downed, Vec3& pos)
{
	IEntity* pEntity = IsCompanion() ? gEnv->pEntitySystem->GetEntity(downed) : 0;
	if (!pEntity)
		return false;
	std::map<string, SHostBody>::const_iterator it = s_hostBodies.find(pEntity->GetName());
	if (it == s_hostBodies.end() || Now() - it->second.at > 5.0f)
		return false;
	pos = it->second.pos;
	return true;
}

float CoopAgent::CompanionSeconds()
{
	// since it could join: its start, or the host's game being ready after a
	// load or a level change, or its last moment in the game (it drops and
	// comes back after a checkpoint load), or a channel's last step on its way
	// in (a slow join goes on: told "cannot join" at 150 s, a player turned it
	// off just before it got in; 2026-11-01). (Not each time the host's game is
	// ready again: in the user's game of 2026-11-01 checkpoints and deaths came
	// within 150 s all along, and he was told nothing in 10 minutes. The time
	// it is not ready is left out instead, see SetHostReady)
	if (!s_proc.hProcess)
		return 0.0f;
	return Now() - std::max(std::max(std::max(s_joinableSince, s_startedAt), s_lastInGame), s_lastJoinStep);
}

void CoopAgent::OnHostWorldChanged()
{
	s_worldChanged = true;
	s_starts = s_proc.hProcess ? 1 : 0;
	s_failureTold = 0;
}

int CoopAgent::CompanionTries()
{
	return s_starts;
}

void CoopAgent::OnDisconnected(int cause)
{
	if (s_joining && (cause == eDC_ContextCorruption || cause == eDC_ProtocolError))
		s_streamBroke = IsCompanion();
}

int CoopAgent::CompanionState()
{
	if (!s_proc.hProcess)
		return s_starts >= 5 ? 3           // 3: its game would not start (tries used up)
			: s_starts > 0 ? 5 : 0;        // 5: its game closed, started again soon
	IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
	while (IActor* pActor = it->Next())
		if (pActor->IsPlayer() && !stricmp(pActor->GetEntity()->GetName(), s_pName->GetString()))
		{
			s_lastInGame = Now();
			// (in for minutes: the 5 starts are for a game that cannot stay, not for a long campaign's few)
			if (Now() - s_startedAt > 300.0f)
				s_starts = 1;
			return 2;
		}
	if (s_readySince < 0.0f)
		return 4;                          // 4: it waits for the host's game to be ready
	return 1;
}
