// Crysis Coop: campaign progress (see CoopSave.h).
//
// CryAction's savegame is single player only: SaveGame / LoadGame refuse to
// run while gEnv->bMultiplayer is set, so the server runs them in single
// player mode for the moment. A load into the running level does two things
// a network server cannot live with, both undone right after it:
//  - it sets the server's player limit to 1 (CGameServerNub::SetMaxPlayers,
//    "when loading a save game ... this is hopefully singleplayer"): everybody
//    else is kicked and nobody can join any more;
//  - the game and physics clocks go back to the time of the save; the network
//    runs on them and stops answering new connections while they are behind.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "StdAfx.h"
#include "CoopText.h"
#include "CoopSave.h"
#include "CoopRevive.h"
#include "CoopProps.h"
#include "CoopHeap.h"
#include "CoopAI.h"
#include "CoopCloud.h"
#include "CoopRelay.h"
#include "Game.h"
#include "GameActions.h"
#include "GameRules.h"
#include "Item.h"
#include "Player.h"
#include "IActorSystem.h"
#include "IItemSystem.h"
#include "ILevelSystem.h"
#include "IViewSystem.h"
#include "IVehicleSystem.h"
#include "IPlayerProfiles.h"
#include "ICryPak.h"
#include "ILoadGame.h"
#include "StringUtils.h"

#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <time.h>

int CoopFlowResendSaveDone(const char* checkpoint); // Nodes/CoopFlowNodes.cpp

namespace
{
	// testing: env COOP_TEST_OLD_SAVEDONE=1 = saves unmarked, nothing sent on
	// after a load (as before 2026-11-04)
	bool OldSaveDone()
	{
		static const bool s_old = getenv("COOP_TEST_OLD_SAVEDONE") != 0;
		return s_old;
	}
}

namespace
{
	// ------------------------------------------------------------------
	// the server's player limit after a load

	struct SRange
	{
		const char* lo;
		const char* hi;
		bool Contains(const void* p) const { return p >= lo && p < hi; }
	};

	bool ModuleRange(const char* name, SRange& r)
	{
		HMODULE h = GetModuleHandleA(name);
		if (!h)
			return false;
		const IMAGE_DOS_HEADER* pDos = (const IMAGE_DOS_HEADER*)h;
		const IMAGE_NT_HEADERS* pNt = (const IMAGE_NT_HEADERS*)((const char*)h + pDos->e_lfanew);
		r.lo = (const char*)h;
		r.hi = r.lo + pNt->OptionalHeader.SizeOfImage;
		return true;
	}

	// the entities each savegame has (taken when it is saved, and right after
	// it is loaded: then the world is the save's): a load the friends stay
	// connected through keeps every entity and removes afterwards the ones
	// the save does not have
	std::map<string, std::set<EntityId> > s_savedIds;

	// the 10 s after a load the world settles in (see Settle)
	float s_settleUntil = -1.0f, s_settleAt = 0.0f;
	// a checkpoint saved before its node sent SaveDone was loaded: sent on
	// then (CoopFlowResendSaveDone), a moment after the load, the older one
	// first; no checkpoint is saved meanwhile (it would lack them)
	std::vector<string> s_resendSaveDone;
	CTimeValue s_resendSaveDoneAt;
	// the savegame loaded last has the mark of a save made after SaveDone
	// (CGame::OnLoadGame: metadata "CoopSaveDone"; an older mod's savegame
	// has none, whatever its progress file says)
	bool s_loadedSaveDone = false;
	// a pending checkpoint saw the dialog lock free after it was reached: a
	// dialog busy now came after it (its SaveDone's own, often)
	bool s_dialogFreeSeen = false;
	float s_shieldUntil = -1.0f;    // coop_load_shield is on till then (the first seconds after a load)
	float s_noMoveCheckUntil = -1.0f;    // a saved "no_move" with no staging is put off till then (ResyncNoMove)
	float s_colliderCheckUntil = -1.0f;  // a saved collider off is given back till then (ResyncCollider)
	int s_sweepFrames = 0;          // ClearDanglingPhysics after a load: frames done
	float s_sweepAt = 0.0f;         // and when next
	std::set<EntityId> s_settleTold;
	int s_settleSlowed = 0;

	// the remote players and what they carry (never in a save)
	void RemotePlayerIds(std::set<EntityId>& out)
	{
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		IActor* pLocal = pFramework->GetClientActor();
		IActorIteratorPtr pActors = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pActors->Next())
		{
			if (!pActor->IsPlayer() || pActor == pLocal)
				continue;
			out.insert(pActor->GetEntityId());
			if (IInventory* pInv = pActor->GetInventory())
				for (int k = 0; k < pInv->GetCount(); ++k)
					if (IEntity* pItem = gEnv->pEntitySystem->GetEntity(pInv->GetItem(k)))
					{
						out.insert(pItem->GetId());
						for (int c = 0; c < pItem->GetChildCount(); ++c)
							out.insert(pItem->GetChild(c)->GetId());
					}
		}
	}

	void CaptureSaveableIds(const string& save)
	{
		std::set<EntityId> remote;
		RemotePlayerIds(remote);
		std::set<EntityId>& ids = s_savedIds[save];
		ids.clear();
		IEntityItPtr pIt = gEnv->pEntitySystem->GetEntityIterator();
		pIt->MoveFirst();
		while (IEntity* pEntity = pIt->Next())
			if (!(pEntity->GetFlags() & ENTITY_FLAG_NO_SAVE) && !remote.count(pEntity->GetId()))
				ids.insert(pEntity->GetId());
	}

	// how the host's inventory differs from his equipment of the checkpoint:
	// a thing missing or owned by nobody, another one in his hands, other
	// accessories on a weapon ("" = none)
	string EquipmentDiff(IActor* pHost, const CoopAI::SInventory& rec)
	{
		IInventory* pInv = pHost->GetInventory();
		if (!pInv)
			return "no inventory";
		IItemSystem* pItems = g_pGame->GetIGameFramework()->GetIItemSystem();
		IEntityClassRegistry* pClasses = gEnv->pEntitySystem->GetClassRegistry();
		string missing, nobodys, diff;
		for (size_t i = 0; i < rec.items.size(); ++i)
		{
			IEntityClass* pClass = pClasses->FindClass(rec.items[i].c_str());
			const EntityId id = pClass ? pInv->GetItemByClass(pClass) : 0;
			CItem* pItem = id ? static_cast<CItem*>(pItems->GetItem(id)) : 0;
			if (!pItem)
				missing += (missing.empty() ? "" : ",") + rec.items[i];
			else if (pItem->GetOwnerId() != pHost->GetEntityId())
				nobodys += (nobodys.empty() ? "" : ",") + rec.items[i];
		}
		if (!missing.empty())
			diff += "missing " + missing + "; ";
		if (!nobodys.empty())
			diff += "owned by nobody " + nobodys + "; ";
		IEntity* pCurrent = gEnv->pEntitySystem->GetEntity(pInv->GetCurrentItem());
		if (!rec.current.empty() && (!pCurrent || stricmp(pCurrent->GetClass()->GetName(), rec.current.c_str())))
			diff += string("in his hands ") + (pCurrent ? pCurrent->GetClass()->GetName() : "nothing") + " instead of " + rec.current + "; ";
		for (std::map<string, std::vector<string> >::const_iterator it = rec.attached.begin(); it != rec.attached.end(); ++it)
		{
			IEntityClass* pClass = pClasses->FindClass(it->first.c_str());
			CItem* pWeapon = pClass ? static_cast<CItem*>(pItems->GetItem(pInv->GetItemByClass(pClass))) : 0;
			if (!pWeapon)
				continue;
			std::set<string> want(it->second.begin(), it->second.end()), have;
			const CItem::TAccessoryMap* pAcc = pWeapon->GetAttachedAccessories();
			for (CItem::TAccessoryMap::const_iterator a = pAcc->begin(); a != pAcc->end(); ++a)
				have.insert(a->first.c_str());
			if (want != have)
				diff += it->first + " with " + string().Format("%d of its %d accessories", (int)have.size(), (int)want.size()) + "; ";
		}
		return diff;
	}

	// committed, writable, unguarded memory
	bool Writable(const void* p, size_t size)
	{
		MEMORY_BASIC_INFORMATION mbi;
		if (!p || !VirtualQuery(p, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT)
			return false;
		if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))
			return false;
		if (!(mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)))
			return false;
		return (const char*)p + size <= (const char*)mbi.BaseAddress + mbi.RegionSize;
	}

	// an int field of a CryAction object that holds the player limit
	struct SField
	{
		const char* object;
		const void* vtable;
		int* value;
	};
	std::vector<SField> s_fields;
	int s_maxPlayers = 0;
	float s_gameTimeBefore = 0.0f;
	int s_physTimeBefore = 0;

	const size_t OBJECT_SCAN = 0x200;

	// CryAction objects (their vtable lies in CryAction.dll) that root points
	// to, depth levels deep; every int field equal to value is remembered.
	// The game server nub (CGameServerNub, which holds the limit) is one of
	// them: the network nub and CryAction's game both point to it.
	void Collect(const char* root, size_t rootSize, int depth, const SRange& action, int value, std::set<const char*>& seen)
	{
		for (size_t off = 0; off + sizeof(void*) <= rootSize; off += sizeof(void*))
		{
			const char* p = *(const char* const*)(root + off);
			if (seen.count(p) || !Writable(p, OBJECT_SCAN))
				continue;
			const void* vtable = *(const void* const*)p;
			if (!action.Contains(vtable))
				continue;
			seen.insert(p);
			for (size_t f = sizeof(void*); f + sizeof(int) <= OBJECT_SCAN; f += sizeof(int))
			{
				if (*(const int*)(p + f) == value)
				{
					SField field = { p, vtable, (int*)(p + f) };
					s_fields.push_back(field);
				}
			}
			if (depth > 1)
				Collect(p, OBJECT_SCAN, depth - 1, action, value, seen);
		}
	}

	void NetLoadBegin()
	{
		s_fields.clear();
		s_gameTimeBefore = gEnv->pTimer->GetCurrTime();
		s_physTimeBefore = gEnv->pPhysicalWorld ? gEnv->pPhysicalWorld->GetiPhysicsTime() : 0;
		ICVar* pMax = gEnv->pConsole->GetCVar("sv_maxplayers");
		s_maxPlayers = pMax ? pMax->GetIVal() : 0;
		SRange action;
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		if (s_maxPlayers <= 1 || !ModuleRange("CryAction.dll", action))
			return;
		std::set<const char*> seen;
		if (const char* pNub = (const char*)pFramework->GetServerNetNub())
			if (Writable(pNub, 0x400))
				Collect(pNub, 0x400, 1, action, s_maxPlayers, seen);
		if (Writable(pFramework, 0x400))
			Collect((const char*)pFramework, 0x400, 2, action, s_maxPlayers, seen);
	}

	int NetLoadEnd()
	{
		const float gameTime = gEnv->pTimer->GetCurrTime();
		const int physTime = gEnv->pPhysicalWorld ? gEnv->pPhysicalWorld->GetiPhysicsTime() : 0;
		if (gameTime < s_gameTimeBefore)
			gEnv->pTimer->SetTimer(ITimer::ETIMER_GAME, s_gameTimeBefore);
		if (gEnv->pPhysicalWorld && physTime < s_physTimeBefore)
			gEnv->pPhysicalWorld->SetiPhysicsTime(s_physTimeBefore);

		int restored = 0;
		for (size_t i = 0; i < s_fields.size(); ++i)
		{
			const SField& f = s_fields[i];
			// the same object is still there and its limit went down to one player
			if (!Writable(f.object, OBJECT_SCAN) || *(const void* const*)f.object != f.vtable || *f.value != 1)
				continue;
			*f.value = s_maxPlayers;
			++restored;
		}
		CoopAI::ResetHitchTimer();
		CryLogAlways("[CoopSave] after the load: player limit %d %s (%d candidates); game clock of the save %.1f s, before the load %.1f s", s_maxPlayers,
			restored == 1 ? "restored" : restored ? "restored in several places" : "NOT FOUND", (int)s_fields.size(), gameTime, s_gameTimeBefore);
		s_fields.clear();
		return restored;
	}

	// ------------------------------------------------------------------
	// campaigns: every game started with coop_host is a campaign of its own,
	// kept in %USER%/SaveGames/coop/<id>/ (progress.txt: the last checkpoint,
	// progress_prev.txt: the one before). Its savegames are
	// coop_checkpoint_<id>_a / _b, used in turn.

	const char* const COOP_DIR = "%USER%/SaveGames/coop";
	const char* const LEGACY_PROGRESS = "%USER%/SaveGames/coop_progress.txt";
	const char* const LEGACY_PROGRESS_PREV = "%USER%/SaveGames/coop_progress_prev.txt";
	const char* const SAVE_EXT = ".CRYSISJMSF";
	const char* const LEVELS[] = { "island", "village", "rescue", "harbor", "tank", "mine", "core", "ice", "sphere", "ascension", "fleet" };

	struct SProgress
	{
		string campaign;    // 16 hex digits
		string name;
		string level;       // short name: rescue
		string save;        // CryAction savegame name
		string checkpoint;
		string time;
		unsigned int stamp; // unix time of the checkpoint
		string host;        // the host's player key (CoopAI::PlayerKey)
		string hostname;
		std::map<string, CoopAI::SInventory> players;   // by player key, the host too
		bool aiQuiet;       // saved with the other players' AI off (0.11.3+)
		bool saveDone;      // its checkpoint node sent SaveDone first (2026-11-04+): what that starts is in the save
		SProgress() : stamp(0), aiQuiet(false), saveDone(false) {}
	};

	string UserPath(const char* path)
	{
		char buf[ICryPak::g_nMaxPath];
		const char* p = gEnv->pCryPak->AdjustFileName(path, buf, ICryPak::FLAGS_NO_MASTER_FOLDER_MAPPING | ICryPak::FLAGS_FOR_WRITING);
		return p ? string(p) : string(path);
	}

	string CampaignFile(const string& campaign, const char* file)
	{
		return UserPath((string(COOP_DIR) + "/" + campaign + "/" + file).c_str());
	}

	void Split(const string& s, char sep, std::vector<string>& out)
	{
		out.clear();
		size_t start = 0;
		while (start <= s.length())
		{
			size_t end = s.find(sep, start);
			if (end == string::npos)
				end = s.length();
			out.push_back(s.substr(start, end - start));
			start = end + 1;
		}
	}

	unsigned int ParseTime(const string& text)
	{
		struct tm t;
		memset(&t, 0, sizeof(t));
		if (sscanf(text.c_str(), "%d-%d-%d %d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6)
			return 0;
		t.tm_year -= 1900;
		t.tm_mon -= 1;
		t.tm_isdst = -1;
		const time_t v = mktime(&t);
		return v > 0 ? (unsigned int)v : 0;
	}

	string ProgressText(const SProgress& p)
	{
		string text;
		text.Format("version=2\ncampaign=%s\nname=%s\nlevel=%s\nsave=%s\ncheckpoint=%s\ntime=%s\nstamp=%u\nhost=%s\nhostname=%s\naiquiet=%d\n",
			p.campaign.c_str(), p.name.c_str(), p.level.c_str(), p.save.c_str(), p.checkpoint.c_str(), p.time.c_str(), p.stamp,
			p.host.c_str(), p.hostname.c_str(), p.aiQuiet ? 1 : 0);
		if (p.saveDone)
			text += "savedone=1\n";
		for (std::map<string, CoopAI::SInventory>::const_iterator it = p.players.begin(); it != p.players.end(); ++it)
		{
			const CoopAI::SInventory& inv = it->second;
			string items, ammo, line;
			for (size_t i = 0; i < inv.items.size(); ++i)
				items += (i ? "," : "") + inv.items[i];
			for (size_t i = 0; i < inv.ammo.size(); ++i)
			{
				string a;
				a.Format("%s%s:%d", i ? "," : "", inv.ammo[i].first.c_str(), inv.ammo[i].second);
				ammo += a;
			}
			// the accessories: SCAR:Silencer+Reflex;FY71:AssaultScope (an older
			// mod reads the first five fields)
			string attached;
			for (std::map<string, std::vector<string> >::const_iterator w = inv.attached.begin(); w != inv.attached.end(); ++w)
			{
				attached += (attached.empty() ? "" : ";") + w->first + ":";
				for (size_t i = 0; i < w->second.size(); ++i)
					attached += (i ? "+" : "") + w->second[i];
			}
			line.Format("player=%s\t%s\t%s\t%s\t%s\t%s\n", it->first.c_str(), inv.name.c_str(), inv.current.c_str(), items.c_str(), ammo.c_str(),
				attached.c_str());
			text += line;
		}
		return text;
	}

	void ParseProgress(const string& text, SProgress& p)
	{
		std::vector<string> lines, fields, list, pair;
		Split(text, '\n', lines);
		int version = 1;
		for (size_t l = 0; l < lines.size(); ++l)
		{
			const string s = string(lines[l]).TrimRight("\r");
			const size_t eq = s.find('=');
			if (eq == string::npos)
				continue;
			const string key = s.substr(0, eq), value = s.substr(eq + 1);
			if (key == "version")
				version = atoi(value.c_str());
			else if (key == "campaign")
				p.campaign = value;
			else if (key == "name")
				p.name = value;
			else if (key == "level")
				p.level = value;
			else if (key == "save")
				p.save = value;
			else if (key == "checkpoint")
				p.checkpoint = value;
			else if (key == "time")
				p.time = value;
			else if (key == "stamp")
				p.stamp = (unsigned int)strtoul(value.c_str(), 0, 10);
			else if (key == "host")
				p.host = value;
			else if (key == "hostname")
				p.hostname = value;
			else if (key == "aiquiet")
				p.aiQuiet = atoi(value.c_str()) != 0;
			else if (key == "savedone")
				p.saveDone = atoi(value.c_str()) != 0;
			else if (key == "player")
			{
				// version 1 (mod 0.3): name current items ammo
				// version 2: key name current items ammo
				Split(value, '\t', fields);
				if (version < 2)
					fields.insert(fields.begin(), "name:" + (fields.empty() ? string() : fields[0]));
				if (fields.size() < 5 || fields[0].length() < 4)
					continue;
				CoopAI::SInventory& inv = p.players[fields[0]];
				inv.name = fields[1];
				inv.current = fields[2];
				Split(fields[3], ',', list);
				for (size_t i = 0; i < list.size(); ++i)
					if (!list[i].empty())
						inv.items.push_back(list[i]);
				Split(fields[4], ',', list);
				for (size_t i = 0; i < list.size(); ++i)
				{
					Split(list[i], ':', pair);
					if (pair.size() == 2 && !pair[0].empty())
						inv.ammo.push_back(std::make_pair(pair[0], atoi(pair[1].c_str())));
				}
				if (fields.size() > 5)
				{
					std::vector<string> weapons, kinds;
					Split(fields[5], ';', weapons);
					for (size_t w = 0; w < weapons.size(); ++w)
					{
						Split(weapons[w], ':', pair);
						if (pair.size() != 2 || pair[0].empty())
							continue;
						std::vector<string>& on = inv.attached[pair[0]];
						Split(pair[1], '+', kinds);
						for (size_t k = 0; k < kinds.size(); ++k)
							if (!kinds[k].empty())
								on.push_back(kinds[k]);
					}
				}
			}
		}
		if (!p.stamp)
			p.stamp = ParseTime(p.time);
	}

	bool ReadFile(const string& path, std::vector<char>& out)
	{
		FILE* f = fopen(path.c_str(), "rb");
		if (!f)
			return false;
		fseek(f, 0, SEEK_END);
		const long size = ftell(f);
		fseek(f, 0, SEEK_SET);
		out.resize(size > 0 ? size : 0);
		const bool ok = size <= 0 || fread(&out[0], 1, size, f) == (size_t)size;
		fclose(f);
		return ok;
	}

	bool WriteFile(const string& path, const void* data, size_t size)
	{
		FILE* f = fopen(path.c_str(), "wb");
		if (!f)
			return false;
		const bool ok = !size || fwrite(data, 1, size, f) == size;
		fclose(f);
		return ok;
	}

	bool ReadProgress(const string& path, SProgress& p)
	{
		std::vector<char> data;
		if (!ReadFile(path, data) || data.empty())
			return false;
		ParseProgress(string(&data[0], data.size()), p);
		return !p.level.empty() && !p.save.empty();
	}

	bool WriteProgress(const string& path, const SProgress& p)
	{
		const string text = ProgressText(p);
		if (WriteFile(path, text.c_str(), text.length()))
			return true;
		CryLogAlways("[CoopSave] cannot write %s", path.c_str());
		return false;
	}

	// where CryAction keeps a savegame of this profile (the folder the last
	// save went to, else the profile manager's rule: CGame::OnSaveGame)
	string s_engineSaveDir;         // resolved, with the profile prefix: ".../SaveGames/default_"
	string EngineSavePath(const string& save)
	{
		if (!s_engineSaveDir.empty())
			return s_engineSaveDir + save;
		IPlayerProfileManager* pManager = g_pGame->GetIGameFramework()->GetIPlayerProfileManager();
		const char* user = pManager ? pManager->GetCurrentUser() : 0;
		IPlayerProfile* pProfile = pManager && user ? pManager->GetCurrentProfile(user) : 0;
		const char* profile = pProfile ? pProfile->GetName() : "default";
		const char* shared = pManager ? pManager->GetSharedSaveGameFolder() : 0;
		if (shared && *shared)
			return UserPath((string(shared) + "/" + profile + "_" + save).c_str());
		return UserPath((string("%USER%/Profiles/") + profile + "/SaveGames/" + save).c_str());
	}

	void MakeDirs(const string& campaign)
	{
		gEnv->pCryPak->MakeDir(UserPath(COOP_DIR).c_str());
		gEnv->pCryPak->MakeDir(CampaignFile(campaign, "").c_str());
	}

	// the campaigns on this PC, newest first
	void ListLocal(std::vector<SProgress>& out)
	{
		out.clear();
		WIN32_FIND_DATAA fd;
		HANDLE h = FindFirstFileA((UserPath(COOP_DIR) + "/*").c_str(), &fd);
		if (h == INVALID_HANDLE_VALUE)
			return;
		do
		{
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || strlen(fd.cFileName) != 16)
				continue;
			SProgress p;
			if (ReadProgress(CampaignFile(fd.cFileName, "progress.txt"), p))
			{
				p.campaign = fd.cFileName;
				out.push_back(p);
			}
		}
		while (FindNextFileA(h, &fd));
		FindClose(h);
		for (size_t i = 0; i < out.size(); ++i)
			for (size_t j = i + 1; j < out.size(); ++j)
				if (out[j].stamp > out[i].stamp)
					std::swap(out[i], out[j]);
	}

	// "no_move" belongs to a staging (Game:PlayerStaging, CPlayer::StagePlayer):
	// after a load, with the host not staged locked, it is off. 0.11.46 saved
	// Harbor's harbor_01 with the intro's lock still on (its unlock had gone to
	// the companion): every load of it left the host unable to move (the
	// user's game, 2026-10-24). CPlayer::Serialize drops such a staging; this
	// puts off a filter left on without one
	void ResyncNoMove(const char* when)
	{
		// (by its name, and the game's own object too)
		CPlayer* pHost = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
		IActionMapManager* pAM = g_pGame->GetIGameFramework()->GetIActionMapManager();
		if (pHost && pAM && pAM->IsFilterEnabled("no_move") && !pHost->IsStagingLocked())
		{
			IActionFilter* pOwn = g_pGameActions ? g_pGameActions->FilterNoMove() : 0;
			const bool own = pOwn && pOwn->Enabled();
			pAM->EnableFilter("no_move", false);
			if (pOwn)
				pOwn->Enable(false);
			static int s_told = 0;
			if (++s_told <= 5)
				CryLogAlways("[CoopStage] %s: \"no_move\" was on with %s not staged: off (the game's own filter %s, now %s)", when,
					pHost->GetEntity()->GetName(), own ? "on" : "off", pAM->IsFilterEnabled("no_move") ? "still on" : "off");
		}
	}

	// The host's collider as a level graph left it: Harbor's intro takes it
	// away (AnimatedCharacter:ColliderMode Disabled, the flow graph's layer)
	// and gives it back at its end; 0.11.46 gave it back to the companion and
	// saved harbor_01 so - after every load of it the host walked on the air
	// at the intro's height (the user's game, 2026-10-25). A load ends any
	// scripted scene (no cutscene running): a collider off is given back. (The
	// animated character puts the saved mode on in its next updates, after
	// the load: the first 10 s, Update; the flow graph's layer first, the
	// script's if that was not it)
	// (not in a vehicle's seat or linked to something: their own layer keeps
	// the collider off there)
	int s_colliderTries = 0;
	void ResyncCollider()
	{
		CPlayer* pHost = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
		IAnimatedCharacter* pAC = pHost ? pHost->GetAnimatedCharacter() : 0;
		IActionMapManager* pAM = g_pGame->GetIGameFramework()->GetIActionMapManager();
		if (!pAC || s_colliderTries < 0)
			return;
		const bool off = pAC->GetPhysicalColliderMode() == eColliderMode_Disabled;
		if (s_colliderTries > 0 && !off)
		{
			CryLogAlways("[CoopStage] after the load: %s's collider was off (a level graph's): given back on the %s layer", pHost->GetEntity()->GetName(),
				s_colliderTries <= 2 ? "flow graph" : "script");
			s_colliderTries = -1;
			return;
		}
		if (!off || pHost->GetSpectatorMode() != 0 || pHost->GetLinkedEntity() || (pAM && pAM->IsFilterEnabled("cutscene")))
			return;
		if (s_colliderTries >= 6)
		{
			CryLogAlways("[CoopStage] after the load: %s's collider stays off (not a level graph's)", pHost->GetEntity()->GetName());
			s_colliderTries = -1;
			return;
		}
		const EColliderModeLayer layer = s_colliderTries < 2 ? eColliderModeLayer_FlowGraph : eColliderModeLayer_Script;
		pAC->RequestPhysicalColliderMode(eColliderMode_Undefined, layer, "CoopSave::ResyncCollider");
		++s_colliderTries;
	}

	// the progress of mod 0.3 (one campaign, no id) becomes a campaign
	void ImportLegacy()
	{
		SProgress p;
		if (!ReadProgress(UserPath(LEGACY_PROGRESS), p))
			return;
		p.campaign = CoopRelay::RandomHex(8);
		p.name = "Campaign (0.3)";
		MakeDirs(p.campaign);
		WriteProgress(CampaignFile(p.campaign, "progress.txt"), p);
		SProgress prev;
		if (ReadProgress(UserPath(LEGACY_PROGRESS_PREV), prev))
		{
			prev.campaign = p.campaign;
			prev.name = p.name;
			WriteProgress(CampaignFile(p.campaign, "progress_prev.txt"), prev);
		}
		DeleteFileA(UserPath(LEGACY_PROGRESS).c_str());
		DeleteFileA(UserPath(LEGACY_PROGRESS_PREV).c_str());
		CryLogAlways("[CoopSave] the co-op progress of mod 0.3 is now the campaign \"%s\"", p.name.c_str());
	}

	// ------------------------------------------------------------------
	// saving

	ICVar* s_pCheckpoints = 0;
	bool s_pending = false;
	string s_pendingName;
	float s_pendingFor = 0.0f;

	// Before a checkpoint is saved the soldiers forget the other players
	// (friends, the AI companion): those are not in the savegame, and a
	// soldier who still had one of them as a target came back from the load
	// with an empty target: the AI system crashed on the first update
	// (CPuppet::UpdatePuppetInternalState). Their AI objects are switched off
	// a moment (the soldiers drop them as they do a downed player), the game
	// is saved, and they are switched on again.
	std::vector<EntityId> s_quieted;
	float s_quietUntil = -1.0f;

	bool QuietRemotePlayers()
	{
		s_quieted.clear();
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		IActor* pLocal = pFramework->GetClientActor();
		IActorIteratorPtr pIt = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pIt->Next())
		{
			if (!pActor->IsPlayer() || pActor == pLocal)
				continue;
			IAIObject* pAI = pActor->GetEntity()->GetAI();
			if (pAI && pAI->IsEnabled())
			{
				pAI->Event(AIEVENT_DISABLE, 0);
				s_quieted.push_back(pActor->GetEntityId());
			}
		}
		return !s_quieted.empty();
	}

	void UnquietRemotePlayers()
	{
		for (size_t i = 0; i < s_quieted.size(); ++i)
		{
			IActor* pActor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(s_quieted[i]);
			IAIObject* pAI = pActor ? pActor->GetEntity()->GetAI() : 0;
			// a downed one stays off (no target while he waits to be revived)
			if (pAI && !pAI->IsEnabled() && pActor->GetHealth() > 0)
				pAI->Event(AIEVENT_ENABLE, 0);
		}
		s_quieted.clear();
	}
	float s_retryTimer = 0.0f;
	string s_readyLevel;            // the coop level the server runs
	bool s_levelStartSaved = false;
	// the campaign the host plays (empty: none yet, the first checkpoint
	// starts one)
	string s_campaign;
	string s_campaignName;
	string s_lastSave;              // the savegame slot written last
	string s_lastEngineFile;        // CryAction's file of the last savegame
	SProgress s_load;               // the checkpoint loading or loaded last
	string s_worldSave;             // the savegame the running world is (loaded or saved last), "" none
	float s_prevNewerAt = -100.0f;  // PreviousIsNewer looked at the files then (-100: look again)
	string s_menuStatus;            // what the co-op menu shows as the last result

	const char* ShortLevelName(const char* level)
	{
		const char* p = level ? level : "";
		for (const char* q = p; *q; ++q)
			if (*q == '/' || *q == '\\')
				p = q + 1;
		if (!strnicmp(p, "coop_", 5))
			p += 5;
		return p;
	}

	void StartCampaign(const string& name)
	{
		std::vector<SProgress> local;
		ListLocal(local);
		s_campaign = CoopRelay::RandomHex(8);
		s_campaignName = name;
		if (s_campaignName.empty())
			s_campaignName.Format("Campaign %d", (int)local.size() + 1);
		s_lastSave.clear();
		CoopText::Say("[CoopSave] new campaign \"%s\" (%s)", s_campaignName.c_str(), s_campaign.c_str());
	}

	// the AI system writes every object into the log while it (de)serializes
	// with verbose AI logging: seconds of stall
	struct SQuietAILog
	{
		ICVar* pVars[2];
		int values[2];
		SQuietAILog()
		{
			const char* names[2] = { "ai_LogFileVerbosity", "ai_LogConsoleVerbosity" };
			for (int i = 0; i < 2; ++i)
			{
				pVars[i] = gEnv->pConsole->GetCVar(names[i]);
				values[i] = pVars[i] ? pVars[i]->GetIVal() : 0;
				if (pVars[i])
					pVars[i]->Set(0);
			}
		}
		~SQuietAILog()
		{
			for (int i = 0; i < 2; ++i)
				if (pVars[i])
					pVars[i]->Set(values[i]);
		}
	};

	// the other players are not part of a single player save: their actors
	// and everything they carry are left out (ENTITY_FLAG_NO_SAVE) meanwhile
	void MarkUnsaved(IEntity* pEntity, std::vector<EntityId>& marked)
	{
		if (!pEntity || (pEntity->GetFlags() & ENTITY_FLAG_NO_SAVE))
			return;
		pEntity->SetFlags(pEntity->GetFlags() | ENTITY_FLAG_NO_SAVE);
		marked.push_back(pEntity->GetId());
		for (int i = 0; i < pEntity->GetChildCount(); ++i)
			MarkUnsaved(pEntity->GetChild(i), marked);
	}

	void MarkRemotePlayersUnsaved(std::vector<EntityId>& marked)
	{
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		IActor* pLocal = pFramework->GetClientActor();
		IActorIteratorPtr pIt = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pIt->Next())
		{
			if (!pActor->IsPlayer() || pActor == pLocal)
				continue;
			MarkUnsaved(pActor->GetEntity(), marked);
			if (IInventory* pInv = pActor->GetInventory())
				for (int i = 0; i < pInv->GetCount(); ++i)
					MarkUnsaved(gEnv->pEntitySystem->GetEntity(pInv->GetItem(i)), marked);
		}
	}

	void ClearUnsaved(const std::vector<EntityId>& marked)
	{
		for (size_t i = 0; i < marked.size(); ++i)
			if (IEntity* pEntity = gEnv->pEntitySystem->GetEntity(marked[i]))
				pEntity->SetFlags(pEntity->GetFlags() & ~ENTITY_FLAG_NO_SAVE);
	}

	// why a checkpoint cannot be saved right now (0: it can)
	const char* CannotSave()
	{
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		if (!pFramework->IsGameStarted() || !CoopAI::IsCoopSession())
			return "no coop game";
		if (IViewSystem* pView = pFramework->GetIViewSystem())
			if (pView->IsPlayingCutScene())
				return "cutscene";
		if (!pFramework->CanSave())
			return "saving not allowed now";
		IActor* pHost = pFramework->GetClientActor();
		if (!pHost || pHost->GetHealth() <= 0)
			return "the host is dead";
		if (CoopAI::IsAirborne(pHost->GetEntityId()))
			return "the host is in the air";
		// not in the middle of a story dialog: the load does not bring it back
		// and its level's dialog lock would stay busy (no more story voices)
		// (a dialog that began after the checkpoint was reached - what its
		// SaveDone started - is waited for longer: saved in the middle of it,
		// the load would not finish it and what comes after it never came;
		// the dialog lock's own watchdog frees a stuck one)
		if (CoopAI::DialogBusy() && (s_pendingFor < 60.0f || (s_dialogFreeSeen && s_pendingFor < 180.0f)))
			return "a story dialog is playing";
		if (!s_resendSaveDone.empty())
			return "a checkpoint's missed SaveDone is sent first";
		return 0;
	}

	void Notify(const char* msg)
	{
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->SendTextMessage(eTextMessageInfo, msg, eRMI_ToRemoteClients);
	}

	// on the host's own screen (in the game) and in the console
	void TellHost(const char* msg)
	{
		CoopText::Say("[CoopSave] %s", msg);
		if (g_pGame->GetIGameFramework()->IsGameStarted())
			if (CGameRules* pRules = g_pGame->GetGameRules())
				pRules->OnTextMessage(eTextMessageError, msg);
	}

	// a checkpoint for the cloud: "CCSV" ver progress_len progress save_len save
	void UploadCheckpoint(const SProgress& p)
	{
		std::vector<char> save;
		const string savePath = !s_lastEngineFile.empty() ? s_lastEngineFile : EngineSavePath(p.save);
		if (!ReadFile(savePath, save) || save.empty())
		{
			CryLogAlways("[CoopCloud] savegame %s not found: the checkpoint stays on this PC", savePath.c_str());
			return;
		}
		const string text = ProgressText(p);
		std::vector<char> blob;
		blob.reserve(16 + text.length() + save.size());
		const unsigned int head[3] = { 1, (unsigned int)text.length(), 0 };
		blob.insert(blob.end(), "CCSV", "CCSV" + 4);
		blob.insert(blob.end(), (const char*)&head[0], (const char*)&head[0] + 8);
		blob.insert(blob.end(), text.begin(), text.end());
		const unsigned int saveLen = (unsigned int)save.size();
		blob.insert(blob.end(), (const char*)&saveLen, (const char*)&saveLen + 4);
		blob.insert(blob.end(), save.begin(), save.end());
		CoopCloud::Upload(p.campaign, blob);
	}

	bool SaveCheckpoint(const string& name)
	{
		// (how long the save stood the game still: the user's checkpoints were
		// 0.34-0.41 s frames, 2026-11-04)
		const DWORD tStart = GetTickCount();
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		if (s_campaign.empty())
			StartCampaign("");
		string save;
		save.Format("coop_checkpoint_%s_%c%s", s_campaign.c_str(), s_lastSave.length() > strlen(SAVE_EXT) + 1 && s_lastSave[s_lastSave.length() - strlen(SAVE_EXT) - 1] == 'a' ? 'b' : 'a', SAVE_EXT);

		SProgress progress;
		progress.campaign = s_campaign;
		progress.name = s_campaignName;
		progress.level = s_readyLevel;
		progress.save = save;
		progress.checkpoint = name;
		progress.aiQuiet = true;
		// (testing: COOP_TEST_OLD_SAVEDONE=1 saves as before, without it)
		progress.saveDone = !OldSaveDone();
		char stamp[64];
		const time_t now = time(0);
		strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
		progress.time = stamp;
		progress.stamp = (unsigned int)now;
		if (IActor* pHost = pFramework->GetClientActor())
		{
			progress.host = CoopAI::PlayerKey(pHost);
			progress.hostname = pHost->GetEntity()->GetName();
		}
		CoopAI::CollectInventories(progress.players, true);

		std::vector<EntityId> unsaved;
		MarkRemotePlayersUnsaved(unsaved);
		CaptureSaveableIds(save);
		bool ok;
		DWORD engineMs = 0;
		s_lastEngineFile.clear();
		{
			SQuietAILog quiet;
			const bool mp = gEnv->bMultiplayer;
			gEnv->bMultiplayer = false;
			const DWORD tEngine = GetTickCount();
			ok = pFramework->SaveGame(save.c_str(), true, true, eSGR_QuickSave, true, name.c_str());
			engineMs = GetTickCount() - tEngine;
			gEnv->bMultiplayer = mp;
		}
		ClearUnsaved(unsaved);
		if (!ok)
		{
			CryLogAlways("[CoopSave] checkpoint %s: the game refused to save", name.c_str());
			return false;
		}
		s_worldSave = save;
		s_prevNewerAt = -100.0f;

		// the previous checkpoint stays as progress_prev.txt (its savegame is the
		// other slot)
		MakeDirs(s_campaign);
		const string cur = CampaignFile(s_campaign, "progress.txt"), prev = CampaignFile(s_campaign, "progress_prev.txt");
		// (progress.txt names the checkpoint played from. If it does not -
		// the one loaded could not be made current - that one is the
		// previous now: its savegame is the slot this save left alone, the
		// other slot's progress would name the savegame just written over)
		SProgress was;
		if (!s_lastSave.empty() && !stricmp(s_load.save.c_str(), s_lastSave.c_str()) && ReadProgress(cur, was) && stricmp(was.save.c_str(), s_lastSave.c_str()))
		{
			CryLogAlways("[CoopSave] progress.txt named %s, not the checkpoint loaded (%s): that one is the previous checkpoint", was.checkpoint.c_str(), s_load.checkpoint.c_str());
			SProgress loaded = s_load;
			loaded.campaign = s_campaign;
			WriteProgress(prev, loaded);
		}
		else
			MoveFileExA(cur.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
		WriteProgress(cur, progress);
		s_lastSave = save;
		CryLogAlways("[CoopSave] checkpoint %s saved: campaign \"%s\", %s, %s (%d players' equipment)", name.c_str(), s_campaignName.c_str(),
			progress.level.c_str(), save.c_str(), (int)progress.players.size());
		s_menuStatus.Format("Saved: checkpoint %s, %s", name.c_str(), stamp);
		Notify("@game_saved");
		if (CoopCloud::Enabled())
			UploadCheckpoint(progress);
		CryLogAlways("[CoopSave] the save took %u ms (the engine's SaveGame %u ms)", (unsigned)(GetTickCount() - tStart), (unsigned)engineMs);
		return true;
	}

	// ------------------------------------------------------------------
	// coop_continue / coop_campaigns: the campaigns on this PC and in the
	// cloud, the newest checkpoint of the one chosen (downloaded if the cloud
	// has a newer one), then its level is hosted and the save loaded into it

	enum ELoadState
	{
		eLS_None,
		eLS_WaitMap,    // the level is about to be hosted (CoopRelay::RestartGame)
		eLS_WaitLevel,  // the level is being hosted
		eLS_Loading,
	};
	ELoadState s_loadState = eLS_None;
	float s_loadWait = 0.0f;
	bool s_loadInPlace = false;     // into the level that runs, no level load (a checkpoint of this level)
	bool s_loadKeepClients = false; // and the friends stay connected
	bool s_loadPrevious = false;    // the campaign's previous checkpoint (progress_prev.txt) is the one loading
	ICVar* s_pLoadInPlace = 0;
	ICVar* s_pLoadKeep = 0;
	ICVar* s_pLoadAIReset = 0;

	// ---- the friends (and the AI companion) stay connected through a load
	// into the running level. CryAction's load (CGameSerialize::LoadGame)
	// ends with GetGameServerNub()->SetMaxPlayers(1), which disconnects
	// every client at once; and on a network server it deletes every entity
	// not flagged unremovable (single player's level entities are, a network
	// level's not): the friends' players and their things, the level's
	// objects, so the clients would lose their whole world. For the load:
	// that call skipped, the level's own entities, the friends' players and
	// their things unremovable (kept with their ids and network binding, the
	// save is serialized into them as in single player); after it what the
	// load re-created or changed is sent to the clients again
	const unsigned KICK_CALL_RVA = 0x122E65;    // CryAction 6156: E8 -> CGameServerNub::SetMaxPlayers, after "push 1"
	const unsigned char KICK_CALL[5] = { 0xE8, 0xB6, 0xB2, 0x0B, 0x00 };
	const unsigned char KICK_SKIP[5] = { 0x83, 0xC4, 0x04, 0x90, 0x90 };  // add esp,4 (the pushed 1)

	bool PatchKick(bool skip)
	{
		HMODULE h = GetModuleHandleA("CryAction.dll");
		if (!h)
			return false;
		unsigned char* p = (unsigned char*)h + KICK_CALL_RVA;
		if (memcmp(p, skip ? KICK_CALL : KICK_SKIP, 5))
			return false;
		DWORD old = 0;
		if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old))
			return false;
		memcpy(p, skip ? KICK_SKIP : KICK_CALL, 5);
		VirtualProtect(p, 5, old, &old);
		FlushInstructionCache(GetCurrentProcess(), p, 5);
		return true;
	}

	// ---- a dialog's actor with no health ends the dialog at once (CryAction
	// CDialogActorContext::Update: IActor::GetHealth() <= 0, "has died.
	// Aborting."). A co-op player who is down is not dead, a friend revives
	// him: the radio talk the host speaks stopped mid-line whenever he went
	// down and was never played again (the user's game of 2026-11-02). That
	// call reads a player's health as at least 1 in a co-op game; the AI's as
	// it is. (testing: COOP_TEST_OLD_DIALOG=1 in the environment leaves it)
	const unsigned DIALOG_HEALTH_RVA = 0x1C7168;   // CryAction 6156: mov edx,[eax+60h]; call edx (ecx: the actor, eax: its vtable)
	const unsigned char DIALOG_HEALTH_CALL[5] = { 0x8B, 0x50, 0x60, 0xFF, 0xD2 };

	int __fastcall DialogActorHealth(IActor* pActor)
	{
		const int health = pActor->GetHealth();
		return health <= 0 && pActor->IsPlayer() && CoopAI::IsCoopSession() ? 1 : health;
	}

	void PatchDialogHealth()
	{
		static bool s_done = false;
		if (s_done || getenv("COOP_TEST_OLD_DIALOG"))
			return;
		s_done = true;
		HMODULE h = GetModuleHandleA("CryAction.dll");
		unsigned char* p = h ? (unsigned char*)h + DIALOG_HEALTH_RVA : 0;
		DWORD old = 0;
		if (!p || memcmp(p, DIALOG_HEALTH_CALL, 5) || !VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old))
		{
			CryLogAlways("[CoopSave] this CryAction.dll is not the one known: a dialog ends when its speaker goes down");
			return;
		}
		p[0] = 0xE8;
		*(int*)(p + 1) = (int)((DWORD)&DialogActorHealth - (DWORD)(p + 5));
		VirtualProtect(p, 5, old, &old);
		FlushInstructionCache(GetCurrentProcess(), p, 5);
		CryLogAlways("[CoopSave] a dialog goes on when its speaker is down (revived)");
	}

	// ---- what the AI perceived, after a load. Each soldier and AI vehicle
	// keeps the AI objects it perceived in a map keyed by them; the save names
	// them by id and the load looks them up again. A friend or the companion
	// the save does not have comes back as a null key, and the AI system
	// crashed on that AI's first update (CryAISystem+0x14C8E2). The AI was
	// reset after such a load instead, which turned off every crewed AI
	// vehicle (they move by their own AI, switched on only when a driver gets
	// in): a helicopter of a fly-over hung in the air with its rotor running,
	// a convoy stood still. Now during the load the perception map is read
	// through a check that leaves the null keys out, and the AI stays as saved
	const unsigned PERCEPTION_ADD_CALL_RVA = 0x157E18;  // CryAISystem 6156, CPuppet's serialization: E8 -> add a perceived target (key, &target), thiscall, ret 8
	const unsigned PERCEPTION_ADD_RVA = 0x156AA0;
	const unsigned char PERCEPTION_BEFORE[12] = { 0x8B, 0x54, 0x24, 0x10, 0x8D, 0x4C, 0x24, 0x48, 0x51, 0x52, 0x8B, 0xCE };  // mov edx,[esp+10h]; lea ecx,[esp+48h]; push ecx; push edx; mov ecx,esi
	DWORD s_perceptionAdd = 0;      // the AI system's own function
	int s_perceptionDropped = 0;

	__declspec(naked) void PerceptionAddChecked()
	{
		__asm
		{
			cmp dword ptr [esp + 4], 0
			jne add_it
			inc dword ptr [s_perceptionDropped]
			ret 8
		add_it:
			jmp dword ptr [s_perceptionAdd]
		}
	}

	// check: the call goes through PerceptionAddChecked (false: back to the AI system's own)
	bool PatchPerception(bool check)
	{
		HMODULE h = GetModuleHandleA("CryAISystem.dll");
		if (!h)
			return false;
		unsigned char* p = (unsigned char*)h + PERCEPTION_ADD_CALL_RVA;
		const DWORD own = (DWORD)h + PERCEPTION_ADD_RVA;
		const DWORD checked = (DWORD)&PerceptionAddChecked;
		if (memcmp(p - sizeof(PERCEPTION_BEFORE), PERCEPTION_BEFORE, sizeof(PERCEPTION_BEFORE)) || p[0] != 0xE8)
			return false;
		const DWORD target = (DWORD)(p + 5) + *(int*)(p + 1);
		if (target != (check ? own : checked))
			return false;
		DWORD old = 0;
		if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old))
			return false;
		s_perceptionAdd = own;
		*(int*)(p + 1) = (int)((check ? checked : own) - (DWORD)(p + 5));
		VirtualProtect(p, 5, old, &old);
		FlushInstructionCache(GetCurrentProcess(), p, 5);
		return true;
	}

	struct SKeep
	{
		bool on;
		std::vector<EntityId> flagged;              // made unremovable for the load
		std::map<EntityId, IEntity*> before;        // every entity before it
		std::map<EntityId, bool> alive;             // the AI's actors: alive before it
		std::vector<int> channels;                  // the friends' channels
		EntityId hostVehicle;                       // the host's seat before it (alive)
		int hostSeat;
		SKeep() : on(false), hostVehicle(0), hostSeat(-1) {}
	};
	SKeep s_keep;

	void KeepUnremovable(IEntity* pEntity)
	{
		if (pEntity && !(pEntity->GetFlags() & ENTITY_FLAG_UNREMOVABLE))
		{
			pEntity->SetFlags(pEntity->GetFlags() | ENTITY_FLAG_UNREMOVABLE);
			s_keep.flagged.push_back(pEntity->GetId());
		}
	}

	bool ReadSavedIds(const string& save, std::vector<EntityId>& ids);

	// before the load: false = the old way (the friends are disconnected)
	bool KeepBegin()
	{
		s_keep = SKeep();
		if (!s_pLoadKeep || !s_pLoadKeep->GetIVal() || !gEnv->bServer)
			return false;
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		IActor* pLocal = pFramework->GetClientActor();
		std::vector<IActor*> players;
		IActorIteratorPtr pActors = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pActors->Next())
			if (pActor->IsPlayer() && pActor != pLocal && static_cast<CActor*>(pActor)->GetChannelId())
				players.push_back(pActor);
		if (players.empty())
		{
			CryLogAlways("[CoopSave] no friend in the game to keep through the load");
			return false;
		}
		if (!s_savedIds.count(s_load.save))
		{
			// (a checkpoint of another game, the one before say: the save's
			// own list of its entities, as after every load. The companion
			// went out and joined again a minute later for the first load of
			// the checkpoint before, the autotester's load-prev-checkpoint)
			std::vector<EntityId> ids;
			if (!ReadSavedIds(s_load.save, ids) || ids.empty())
			{
				CryLogAlways("[CoopSave] %s was not saved or loaded in this game and its list of entities is not readable: the load disconnects the friends (they join again)", s_load.save.c_str());
				return false;
			}
			// (a save of another game: an id of it that is something else in
			// this world - made in this game, not the level's, not one of the
			// world's own save - would get the save's things loaded into it;
			// then the old way, the review)
			const std::set<EntityId>* pWorld = !s_worldSave.empty() && s_savedIds.count(s_worldSave) ? &s_savedIds[s_worldSave] : 0;
			int clash = 0;
			string clashName;
			for (size_t i = 0; i < ids.size(); ++i)
				if (IEntity* pOther = gEnv->pEntitySystem->GetEntity(ids[i]))
					if (!CoopAI::IsLevelEntity(ids[i]) && !(pWorld && pWorld->count(ids[i])))
					{
						if (!clash)
							clashName = pOther->GetName();
						++clash;
					}
			if (clash)
			{
				CryLogAlways("[CoopSave] %s was not saved or loaded in this game and %d of its ids are other things here (%s...): the load disconnects the friends (they join again)",
					s_load.save.c_str(), clash, clashName.c_str());
				return false;
			}
			s_savedIds[s_load.save].insert(ids.begin(), ids.end());
			CryLogAlways("[CoopSave] %s was not saved or loaded in this game: its own list of %d entities taken, the friends stay", s_load.save.c_str(), (int)ids.size());
		}
		if (!PatchKick(true))
		{
			CryLogAlways("[CoopSave] this CryAction.dll is not the one known: the load disconnects the friends (they join again)");
			return false;
		}
		s_keep.on = true;
		if (IVehicle* pVehicle = pLocal && pLocal->GetHealth() > 0 ? pLocal->GetLinkedVehicle() : 0)
			if (IVehicleSeat* pSeat = pVehicle->GetSeatForPassenger(pLocal->GetEntityId()))
			{
				s_keep.hostVehicle = pVehicle->GetEntityId();
				s_keep.hostSeat = (int)pSeat->GetSeatId();
			}
		// a vehicle's seats are the save's after the load
		for (size_t i = 0; i < players.size(); ++i)
			if (IVehicle* pVehicle = players[i]->GetLinkedVehicle())
				if (IVehicleSeat* pSeat = pVehicle->GetSeatForPassenger(players[i]->GetEntityId()))
					pSeat->Exit(false, true);
		IEntityItPtr pIt = gEnv->pEntitySystem->GetEntityIterator();
		pIt->MoveFirst();
		// every entity: the load serializes the save into the ones it has (as
		// single player does with its level's), deletes none (a deleted one
		// would be gone on the clients, a re-created one is not sent to them:
		// the load runs as single player). What the save does not have goes
		// afterwards, in the network game
		// (what the clients do not have, local things like a flock's birds,
		// the load makes anew as in single player)
		INetContext* pNet = pFramework->GetNetContext();
		while (IEntity* pEntity = pIt->Next())
		{
			s_keep.before[pEntity->GetId()] = pEntity;
			if (CoopAI::IsLevelEntity(pEntity->GetId()) || (pNet && pNet->IsBound(pEntity->GetId())))
				KeepUnremovable(pEntity);
		}
		pActors = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pActors->Next())
			if (!pActor->IsPlayer())
				s_keep.alive[pActor->GetEntityId()] = pActor->GetHealth() > 0;
		for (size_t i = 0; i < players.size(); ++i)
		{
			IActor* pPlayer = players[i];
			s_keep.channels.push_back(static_cast<CActor*>(pPlayer)->GetChannelId());
			KeepUnremovable(pPlayer->GetEntity());
			if (IInventory* pInv = pPlayer->GetInventory())
				for (int k = 0; k < pInv->GetCount(); ++k)
					if (IEntity* pItem = gEnv->pEntitySystem->GetEntity(pInv->GetItem(k)))
					{
						KeepUnremovable(pItem);
						for (int c = 0; c < pItem->GetChildCount(); ++c)
							KeepUnremovable(pItem->GetChild(c));
					}
		}
		CryLogAlways("[CoopSave] %d friend(s) stay in the game through the load (%d entities kept)", (int)players.size(), (int)s_keep.flagged.size());
		return true;
	}

	// right after CryAction's load
	void KeepEnd()
	{
		if (!s_keep.on)
			return;
		if (!PatchKick(false))
			CryLogAlways("[CoopSave] the player limit call could not be put back");
		int gone = 0;
		for (size_t i = 0; i < s_keep.flagged.size(); ++i)
			if (IEntity* pEntity = gEnv->pEntitySystem->GetEntity(s_keep.flagged[i]))
				pEntity->SetFlags(pEntity->GetFlags() & ~ENTITY_FLAG_UNREMOVABLE);
			else
				++gone;
		if (gone)
			CryLogAlways("[CoopSave] %d kept entities are gone after the load", gone);
	}

	// ---- the entity ids of a save. CryAction spawns a save's dynamic things
	// with their saved ids, after it broke the save's broken objects again (each
	// piece with the id it had, SetNextSpawnId). A slot holds one entity: when
	// a thing's slot was held by something else (a piece the save no longer
	// has, made again, or anything the save does not have), SpawnEntity handed
	// out that one ("[LoadGame] Spawned Entity ID=128935, DSG11618 (DSG1), with
	// wrong ID=63399", a piece of a tree) and from there on CryAction matched
	// every entity of the save with the data of the next one: ~2000 things, the
	// soldiers' equipment of the whole level not theirs. The user's manual save
	// of 2026-10-14 loaded 219 soldiers who could not fire; loaded into the
	// running level it crashed. Before the load every slot the save needs is
	// made free and kept for its id; a piece made again whose old slot belongs
	// to a thing of the save gets a new id
	const unsigned SLOT_USED_RVA = 0x32F87;    // CryEntitySystem 6156, IsIDUsed: cmp word ptr [ecx+eax*4+72h],0FFFEh (salt buffer at +70h)
	const unsigned char SLOT_USED_CODE[7] = { 0x66, 0x81, 0x7C, 0x81, 0x72, 0xFE, 0xFF };
	const unsigned SALT_BUFFER_OFFSET = 0x70;
	const unsigned FORCED_ID_RVA = 0x36049;    // CryEntitySystem 6156, SpawnEntity: mov eax,[edi+404D4h] (SetNextSpawnId's id)
	const unsigned char FORCED_ID_CODE[6] = { 0x8B, 0x87, 0xD4, 0x04, 0x04, 0x00 };
	const unsigned FORCED_ID_OFFSET = 0x404D4;
	std::map<unsigned, EntityId> s_savedSlots;  // slot -> the saved id kept there for the load
	std::set<unsigned> s_saveSlots;              // every slot the save has an entity in
	std::map<unsigned, EntityId> s_saveIdBySlot;   // every saved id by its slot (also those there before the load)
	std::set<EntityId> s_protected;               // players and what they carry: never removed by the load
	unsigned s_freeSlotCursor = 0;              // where a slot the save does not use is looked for
	bool s_loadIds = false;                     // coop_load_ids

	bool EntitySystemKnown()
	{
		static int s_known = -1;
		if (s_known < 0)
		{
			HMODULE h = GetModuleHandleA("CryEntitySystem.dll");
			s_known = h && !memcmp((const char*)h + SLOT_USED_RVA, SLOT_USED_CODE, sizeof(SLOT_USED_CODE))
				&& !memcmp((const char*)h + FORCED_ID_RVA, FORCED_ID_CODE, sizeof(FORCED_ID_CODE)) ? 1 : 0;
			if (!s_known)
				CryLogAlways("[CoopSave] this CryEntitySystem.dll is not the one known: the save's entity ids are not looked after");
		}
		return s_known == 1;
	}

	// the entity that holds the slot of id, when it is not that id (0: none)
	IEntity* SlotHolder(IEntitySystem* pES, EntityId id)
	{
		if (pES->GetEntity(id) || !pES->IsIDUsed(id))
			return 0;
		const unsigned index = id & 0xFFFF;
		const unsigned short salt = *(const unsigned short*)((const char*)pES + SALT_BUFFER_OFFSET + index * 4);
		const EntityId other = ((EntityId)salt << 16) | index;
		return other != id ? pES->GetEntity(other) : 0;
	}

	// gone now (a load into the running level made the world unremovable;
	// what the load marks for removal goes at the next update)
	bool RemoveNow(IEntitySystem* pES, IEntity* pEntity)
	{
		const EntityId id = pEntity->GetId();
		pEntity->SetFlags(pEntity->GetFlags() & ~ENTITY_FLAG_UNREMOVABLE);
		// (bound to the network, CryAction leaves its removal to the network)
		INetContext* pNet = g_pGame->GetIGameFramework()->GetNetContext();
		const bool bound = pNet && pNet->IsBound(id);
		if (bound && !pNet->UnbindObject(id))
			pNet->SafelyUnbind(id);
		pES->RemoveEntity(id, true);
		if (pES->GetEntity(id))
			pES->DeletePendingEntities();
		if (pES->GetEntity(id))
			CryLogAlways("[CoopSave] %u stays: bound %d (now %d), multiplayer %d", id, (int)bound, pNet ? (int)pNet->IsBound(id) : -1, (int)gEnv->bMultiplayer);
		return !pES->GetEntity(id);
	}

	// the ids of a save's entities (its EntityIDList)
	bool ReadSavedIds(const string& save, std::vector<EntityId>& ids)
	{
		std::vector<char> file;
		if (!ReadFile(EngineSavePath(save), file) || file.size() < 16)
			return false;
		// "RGMH" <version> <header size>, then sections <tag> <size> <data>
		size_t off = memcmp(&file[0], "RGMH", 4) ? 0 : *(const uint32*)&file[8];
		while (off + 8 <= file.size())
		{
			const uint32 size = *(const uint32*)&file[off + 4];
			if (off + 8 + size > file.size())
				return false;
			if (!memcmp(&file[off], "DATC", 4) && size > 4)
			{
				// <uncompressed size> <zlib data>
				size_t textSize = *(const uint32*)&file[off + 8];
				if (!textSize || textSize > 256 * 1024 * 1024)
					return false;
				std::vector<char> text(textSize + 1);
				if (!gEnv->pSystem->DecompressDataBlock(&file[off + 12], size - 4, &text[0], textSize))
					return false;
				text[textSize] = 0;
				const char* list = strstr(&text[0], "<EntityIDList");
				const char* end = list ? strstr(list, "</EntityIDList>") : 0;
				if (!end)
					return false;
				for (const char* p = strstr(list, "v=\""); p && p < end; p = strstr(p + 3, "v=\""))
					if (const EntityId id = (EntityId)strtoul(p + 3, 0, 10))
						ids.push_back(id);
				return true;
			}
			off += 8 + size;
		}
		return false;
	}

	// what a load must never remove to free a saved id's slot: the friends
	// and the AI companion and what they carry (the save has none of them),
	// the host's own player and the game rules. (The host's things may go:
	// the load gives him those of the save)
	void ProtectedIds(std::set<EntityId>& out)
	{
		RemotePlayerIds(out);
		if (IActor* pLocal = g_pGame->GetIGameFramework()->GetClientActor())
			out.insert(pLocal->GetEntityId());
		if (CGameRules* pRules = g_pGame->GetGameRules())
			out.insert(pRules->GetEntityId());
	}

	// A saved id whose slot a player or what one carries holds now: the load
	// that gets the save's ids right would remove it. It removed the AI
	// companion's player (its slot was a silencer's of the save), the friends
	// to keep were none then, and the load threw the companion out of the
	// game (2026-10-15). True: such a slot, the holders in names
	bool ProtectedSlotTaken(const string& save, string& names)
	{
		std::vector<EntityId> ids;
		if (!EntitySystemKnown() || !ReadSavedIds(save, ids))
			return false;
		std::set<EntityId> protect;
		ProtectedIds(protect);
		IEntitySystem* pES = gEnv->pEntitySystem;
		bool taken = false;
		for (size_t i = 0; i < ids.size(); ++i)
		{
			if (pES->GetEntity(ids[i]))
				continue;
			IEntity* pOther = SlotHolder(pES, ids[i]);
			if (pOther && protect.count(pOther->GetId()))
			{
				taken = true;
				if (names.length() < 300)
					names += string().Format(" %s (%u, the save's %u)", pOther->GetName(), pOther->GetId(), ids[i]);
			}
		}
		return taken;
	}

	void PrepareSavedIds(const string& save)
	{
		s_savedSlots.clear();
		s_saveSlots.clear();
		s_freeSlotCursor = 0xFFFC;  // the last slot (the salt buffer's fields follow it)
		if (!EntitySystemKnown())
			return;
		std::vector<EntityId> ids;
		if (!ReadSavedIds(save, ids))
		{
			CryLogAlways("[CoopSave] the entity ids of %s could not be read", save.c_str());
			return;
		}
		IEntitySystem* pES = gEnv->pEntitySystem;
		int freed = 0, kept = 0;
		string names;
		s_saveIdBySlot.clear();
		s_protected.clear();
		ProtectedIds(s_protected);
		for (size_t i = 0; i < ids.size(); ++i)
		{
			s_saveSlots.insert(ids[i] & 0xFFFF);
			s_saveIdBySlot[ids[i] & 0xFFFF] = ids[i];
		}
		for (size_t i = 0; i < ids.size(); ++i)
		{
			const EntityId id = ids[i];
			if (pES->GetEntity(id))
				continue;
			IEntity* pOther = SlotHolder(pES, id);
			if (pOther && s_protected.count(pOther->GetId()))
				pOther = 0;    // (ProtectedSlotTaken let the load go the other way)
			if (pOther)
			{
				if (names.length() < 600)
					names += string().Format(" %s (%s, %u for %u)", pOther->GetName(), pOther->GetClass()->GetName(), pOther->GetId(), id);
				if (RemoveNow(pES, pOther))
					++freed;
			}
			if (!pES->IsIDUsed(id))
			{
				pES->ReserveEntityId(id);
				s_savedSlots[id & 0xFFFF] = id;
				++kept;
			}
		}
		CryLogAlways("[CoopSave] the save's %d entity ids: %d slots kept for them, %d made free (held by things the save does not have)%s%s",
			(int)ids.size(), kept, freed, names.empty() ? "" : ":", names.c_str());
	}

	// an id in a free slot no entity of the save has (0: none), the slot's
	// next salt as the entity system would give it
	EntityId FreeIdOutsideSave(IEntitySystem* pES)
	{
		for (; s_freeSlotCursor > 0x8000; --s_freeSlotCursor)
		{
			if (s_saveSlots.count(s_freeSlotCursor) || pES->IsIDUsed(s_freeSlotCursor))
				continue;
			const unsigned short salt = *(const unsigned short*)((const char*)pES + SALT_BUFFER_OFFSET + s_freeSlotCursor * 4);
			if (salt >= 0x7FFF)
				continue;
			return ((EntityId)(salt + 1) << 16) | s_freeSlotCursor--;
		}
		return 0;
	}

	// testing (coop_test_load_extra): the entities right after a load that
	// the save does not have, by class, the geometry ones with their places
	void LogEntitiesOutsideSave(const string& save)
	{
		std::vector<EntityId> ids;
		if (!ReadSavedIds(save, ids))
			return;
		std::set<EntityId> saved(ids.begin(), ids.end());
		std::map<string, int> byClass;
		string geometry;
		int count = 0;
		IEntityItPtr pIt = gEnv->pEntitySystem->GetEntityIterator();
		while (IEntity* pEntity = pIt->Next())
		{
			if (saved.count(pEntity->GetId()) || (pEntity->GetFlags() & ENTITY_FLAG_NO_SAVE))
				continue;
			++count;
			++byClass[pEntity->GetClass()->GetName()];
			if (!stricmp(pEntity->GetClass()->GetName(), "Default") && geometry.length() < 3000)
			{
				const Vec3 pos = pEntity->GetWorldPos();
				geometry += string().Format(" %u %s (%.1f,%.1f,%.1f)", pEntity->GetId(), pEntity->GetName(), pos.x, pos.y, pos.z);
			}
		}
		string classes;
		for (std::map<string, int>::const_iterator it = byClass.begin(); it != byClass.end(); ++it)
			classes += string().Format(" %s %d", it->first.c_str(), it->second);
		CryLogAlways("[CoopTest] right after LoadGame %d entities the save does not have:%s; geometry:%s", count, classes.c_str(), geometry.c_str());
		// and the save's ids without their entity (another one in the slot: its id)
		string missing;
		int gone = 0;
		for (size_t i = 0; i < ids.size(); ++i)
		{
			if (gEnv->pEntitySystem->GetEntity(ids[i]))
				continue;
			++gone;
			if (missing.length() < 3000)
			{
				IEntity* pOther = SlotHolder(gEnv->pEntitySystem, ids[i]);
				missing += pOther ? string().Format(" %u(slot: %u %s)", ids[i], pOther->GetId(), pOther->GetName()) : string().Format(" %u", ids[i]);
			}
		}
		CryLogAlways("[CoopTest] right after LoadGame %d ids of the save have no entity:%s", gone, missing.c_str());
	}

	// ---- the soldiers' guns after a load. A soldier who dies in the network
	// game loses his things (KillPlayer destroys his inventory, the gun he
	// dropped goes 45 s later); the load brings him back alive and his things
	// with him. A second load of the checkpoint into the running level after
	// he died again (everybody down twice) did not always: a gun "in his
	// hands" that was never selected (the AI cannot fire it; a shotgun fired
	// at the truck it lay by, "by nobody"), his rifle or grenades gone; the
	// user's convoy surrounded him for minutes without a shot. (The load
	// matched things with the wrong data: see the entity ids above.) After
	// every load a soldier whose primary weapon is not his and ready gets his
	// equipment pack again
	// what a load into the running level removes now (made after the save):
	// a thing bound to the network goes only once the network let it go, a
	// moment later, and until then it looks like any other (it is not even
	// "garbage"); the soldiers' check counts it as gone. Soldiers in vehicles
	// kept a gun given after the last load, it went, they were unarmed (14 in
	// the autotester's all-down game, 2026-10-16)
	std::set<EntityId> s_removing;

	bool ArmedAsSaved(IActor* pActor, const char* primary, string& why)
	{
		IItemSystem* pItems = g_pGame->GetIGameFramework()->GetIItemSystem();
		IInventory* pInv = pActor->GetInventory();
		const EntityId self = pActor->GetEntityId();
		bool hasPrimary = false;
		for (int i = 0; i < pInv->GetCount(); ++i)
		{
			const EntityId id = pInv->GetItem(i);
			IItem* pItem = pItems->GetItem(id);
			// (marked for removal is gone: the load into the running level
			// removes the things made after the save in this frame, a gun given
			// after the last load among them; soldiers in vehicles kept those
			// and were left unarmed, 2026-10-16)
			if (!pItem || pItem->GetEntity()->IsGarbage() || s_removing.count(id))
			{
				why.Format("thing %u of his inventory is gone", id);
				return false;
			}
			if (pItem->GetOwnerId() != self)
			{
				why.Format("his %s belongs to %u", pItem->GetEntity()->GetClass()->GetName(), pItem->GetOwnerId());
				return false;
			}
			if (!stricmp(pItem->GetEntity()->GetClass()->GetName(), primary))
				hasPrimary = true;
		}
		if (!hasPrimary)
		{
			why.Format("no %s", primary);
			return false;
		}
		const EntityId current = pInv->GetCurrentItem();
		CItem* pCurrent = current ? static_cast<CItem*>(pItems->GetItem(current)) : 0;
		if (current && (!pCurrent || pCurrent->GetOwnerId() != self || !pCurrent->GetStats().selected))
		{
			why.Format("%s in his hands, not selected", pCurrent ? pCurrent->GetEntity()->GetClass()->GetName() : "a gone thing");
			return false;
		}
		return true;
	}

	int RearmSoldiers(bool checkOnly = false)
	{
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		CGameRules* pRules = g_pGame->GetGameRules();
		IScriptTable* pRulesScript = pRules ? pRules->GetEntity()->GetScriptTable() : 0;
		if (!pRulesScript)
			return 0;
		int rearmed = 0;
		string names;
		std::vector<EntityId> before;    // what the rearmed soldiers had
		IActorIteratorPtr pActors = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pActors->Next())
		{
			IEntity* pEntity = pActor->GetEntity();
			IScriptTable* pScript = pEntity->GetScriptTable();
			IAIObject* pAI = pEntity->GetAI();
			if (pActor->IsPlayer() || pActor->GetHealth() <= 0 || !pAI || !pScript || !pActor->GetInventory())
				continue;
			// (primaryWeapon comes from his equipment pack; without a pack it is
			// BasicAI's "FY71" of a pilot who never had one)
			SmartScriptTable props;
			const char* pack = 0;
			const char* primary = 0;
			if (!pScript->GetValue("Properties", props) || !props->GetValue("equip_EquipmentPack", pack) || !pack || !*pack
				|| !pScript->GetValue("primaryWeapon", primary) || !primary || !*primary)
				continue;
			string why;
			if (ArmedAsSaved(pActor, primary, why))
				continue;
			if (checkOnly)
			{
				if (rearmed < 40)
					names += string().Format(" %s (%s)", pEntity->GetName(), why.c_str());
				++rearmed;
				continue;
			}
			for (int k = 0; k < pActor->GetInventory()->GetCount(); ++k)
				before.push_back(pActor->GetInventory()->GetItem(k));
			// as the level's start equips him (holstered unless his gun is ready);
			// in combat with it in his hands
			Script::CallMethod(pRulesScript, "EquipActor", SmartScriptTable(pScript));
			const bool alerted = pAI->GetProxy() && pAI->GetProxy()->GetAlertnessState() > 0;
			if (alerted && !pActor->GetLinkedVehicle())
			{
				Script::CallMethod(pScript, "HolsterItem", false);
				Script::CallMethod(pScript, "SelectPrimaryWeapon");
			}
			IItem* pNow = pFramework->GetIItemSystem()->GetItem(pActor->GetInventory()->GetCurrentItem());
			if (rearmed < 12)
				names += string().Format(" %s (%s; now %s%s)", pEntity->GetName(), why.c_str(), pNow ? pNow->GetEntity()->GetClass()->GetName() : "holstered",
					alerted ? ", alerted" : "");
			++rearmed;
		}
		// EquipActor empties a soldier's inventory without removing what was in
		// it: ~1200 hidden things owned by nobody stayed after every load of the
		// user's campaign, kept by the next load into the running level and
		// more each time (the autotester's count, 2026-10-15). What they had
		// and nobody holds now goes (a thing another soldier holds stays)
		int removed = 0;
		// (coop_test_rearm_keep_old 1: the old things stay, as before, for comparing)
		ICVar* pKeepOld = gEnv->pConsole->GetCVar("coop_test_rearm_keep_old");
		if (!before.empty() && !(pKeepOld && pKeepOld->GetIVal()))
		{
			std::set<EntityId> held;
			IActorIteratorPtr pAll = pFramework->GetIActorSystem()->CreateActorIterator();
			while (IActor* pActor = pAll->Next())
				if (IInventory* pInv = pActor->GetInventory())
					for (int k = 0; k < pInv->GetCount(); ++k)
						held.insert(pInv->GetItem(k));
			std::sort(before.begin(), before.end());
			before.erase(std::unique(before.begin(), before.end()), before.end());
			for (size_t i = 0; i < before.size(); ++i)
			{
				IEntity* pEntity = gEnv->pEntitySystem->GetEntity(before[i]);
				IItem* pItem = pEntity ? pFramework->GetIItemSystem()->GetItem(before[i]) : 0;
				if (!pItem || held.count(before[i]) || pEntity->GetParent())
					continue;
				if (const EntityId owner = pItem->GetOwnerId())
					if (IActor* pOwner = pFramework->GetIActorSystem()->GetActor(owner))
						if (pOwner->GetInventory() && pOwner->GetInventory()->FindItem(before[i]) >= 0)
							continue;
				pEntity->SetFlags(pEntity->GetFlags() & ~ENTITY_FLAG_UNREMOVABLE);
				gEnv->pEntitySystem->RemoveEntity(before[i]);
				s_removing.insert(before[i]);
				++removed;
			}
		}
		if (rearmed && checkOnly)
			CryLogAlways("[CoopSave] %d soldiers do not have their guns as saved:%s", rearmed, names.c_str());
		else if (rearmed)
			CryLogAlways("[CoopSave] after the load %d soldiers did not have their guns as saved, their equipment again (%d things they had removed):%s", rearmed, removed, names.c_str());
		return rearmed;
	}

	// The things in the world by who has them (coop_test_items): in someone's
	// inventory; naming a soldier or player as owner who does not have it
	// ("orphans": a load into the running level that kept the world matched the
	// soldiers' inventories with the save's things and left the ones they had,
	// ~1100 more after every load of the user's campaign, 2026-10-15); owned
	// by nobody, hidden or lying about; or held by something that is not an
	// actor (a vehicle's gun)
	struct SItemCensus
	{
		int held, orphans, orphansVisible, nobodyHidden, nobodyVisible, other;
		SItemCensus() : held(0), orphans(0), orphansVisible(0), nobodyHidden(0), nobodyVisible(0), other(0) {}
	};

	SItemCensus CountItems(std::vector<EntityId>* pOrphans = 0)
	{
		SItemCensus c;
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		IItemSystem* pItems = pFramework->GetIItemSystem();
		IActorSystem* pActorSystem = pFramework->GetIActorSystem();
		std::set<EntityId> held;
		IActorIteratorPtr pActors = pActorSystem->CreateActorIterator();
		while (IActor* pActor = pActors->Next())
			if (IInventory* pInv = pActor->GetInventory())
				for (int k = 0; k < pInv->GetCount(); ++k)
					held.insert(pInv->GetItem(k));
		IEntityItPtr pIt = gEnv->pEntitySystem->GetEntityIterator();
		pIt->MoveFirst();
		while (IEntity* pEntity = pIt->Next())
		{
			IItem* pItem = pItems->GetItem(pEntity->GetId());
			if (!pItem || pEntity->IsGarbage() || s_removing.count(pEntity->GetId()))
				continue;
			const EntityId owner = pItem->GetOwnerId();
			if (held.count(pEntity->GetId()))
				++c.held;
			else if (owner && pActorSystem->GetActor(owner))
			{
				++c.orphans;
				if (!pEntity->IsHidden())
					++c.orphansVisible;
				else if (pOrphans && !pEntity->GetParent())
					pOrphans->push_back(pEntity->GetId());
			}
			else if (!owner || !gEnv->pEntitySystem->GetEntity(owner))
				++(pEntity->IsHidden() ? c.nobodyHidden : c.nobodyVisible);
			else
				++c.other;
		}
		return c;
	}

	string DescribeItems(const SItemCensus& c)
	{
		return string().Format("%d held, %d orphans (%d of them visible), %d owned by nobody (%d hidden), %d held by things",
			c.held, c.orphans, c.orphansVisible, c.nobodyHidden + c.nobodyVisible, c.nobodyHidden, c.other);
	}

	// A vehicle's gun knows its vehicle (hostId) only from its own saved data.
	// CryAction's load hands an entity the next one's data from a slot something
	// else holds on (coop_load_ids 0); a gun that got none keeps hostId 0, and
	// every later checkpoint saves it so. Such a gun looks for its shells in the
	// pockets of whoever uses it, not in the vehicle: the main gun of the host's
	// tank never fired while the HUD showed the tank's 30 shells, the coaxial gun
	// (it needs none) did (the user's game of 2026-11-02, 0 of 126 vehicle guns
	// on their vehicles in his saves). Single player has each on its vehicle.
	// (testing: COOP_TEST_NO_REMOUNT=1 in the environment leaves them)
	void RemountVehicleWeapons()
	{
		if (!gEnv->bServer || getenv("COOP_TEST_NO_REMOUNT"))
			return;
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		int fixed = 0, all = 0;
		string names;
		IVehicleIteratorPtr pIt = pFramework->GetIVehicleSystem()->CreateVehicleIterator();
		while (IVehicle* pVehicle = pIt->Next())
			for (int i = 0, n = pVehicle->GetWeaponCount(); i < n; ++i)
			{
				IItem* pItem = pFramework->GetIItemSystem()->GetItem(pVehicle->GetWeaponId(i));
				IWeapon* pWeapon = pItem ? pItem->GetIWeapon() : 0;
				// (a vehicle's gun only: after such a load its list could name
				// something else, a rifle someone carries. CryAction gives a seat's
				// gun its vehicle whether it can be mounted or not: the Warrior's
				// cannon cannot)
				CItem* pI = static_cast<CItem*>(pItem);
				IActor* pOwner = pItem ? pFramework->GetIActorSystem()->GetActor(pItem->GetOwnerId()) : 0;
				if (!pWeapon || (!pI->IsMounted() && pI->IsMountable()) || (pOwner && pOwner->GetInventory() && pOwner->GetInventory()->FindItem(pItem->GetEntityId()) >= 0))
					continue;
				++all;
				if (pWeapon->GetHostId() == pVehicle->GetEntityId())
					continue;
				if (fixed < 3)
					names += string().Format("%s%s of %s", names.empty() ? "" : ", ", pItem->GetEntity()->GetClass()->GetName(), pVehicle->GetEntity()->GetName());
				pWeapon->SetHostId(pVehicle->GetEntityId());
				++fixed;
			}
		if (fixed)
			CryLogAlways("[CoopSave] after the load %d of %d vehicle guns were not on their vehicles (their ammo looked for in the gunner's pockets: %s%s): put on them again",
				fixed, all, names.c_str(), fixed > 3 ? "..." : "");
	}

	// after a load (coop_load_rearm 0: not, for testing)
	void RearmAfterLoad()
	{
		const SItemCensus loaded = CountItems();
		RemountVehicleWeapons();
		ICVar* pRearm = gEnv->pConsole->GetCVar("coop_load_rearm");
		if (!pRearm || pRearm->GetIVal())
			RearmSoldiers();
		CryLogAlways("[CoopSave] things after the load: %s; after the soldiers' equipment: %s (serializing %d)", DescribeItems(loaded).c_str(), DescribeItems(CountItems()).c_str(),
			gEnv->pSystem->IsSerializingFile());
		s_removing.clear();
	}

	// with the network game on again: what the clients do not know
	void KeepResync()
	{
		if (!s_keep.on)
			return;
		s_removing.clear();
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		CGameRules* pRules = g_pGame->GetGameRules();
		int revived = 0, killed = 0, pickups = 0, removed = 0, bound = 0;
		// made after the save (soldiers called in, things dropped, shots): not
		// in the loaded world
		const std::set<EntityId>& saved = s_savedIds[s_load.save];
		std::set<EntityId> remote;
		RemotePlayerIds(remote);
		IActor* pLocal = pFramework->GetClientActor();
		// (the things kept through the load: how many are the save's)
		int keptItems = 0, keptItemsSaved = 0, keptItemsUnowned = 0;
		for (size_t i = 0; i < s_keep.flagged.size(); ++i)
		{
			const EntityId id = s_keep.flagged[i];
			IEntity* pEntity = gEnv->pEntitySystem->GetEntity(id);
			if (IItem* pItem = pEntity ? pFramework->GetIItemSystem()->GetItem(id) : 0)
			{
				++keptItems;
				keptItemsSaved += saved.count(id) ? 1 : 0;
				keptItemsUnowned += gEnv->pEntitySystem->GetEntity(pItem->GetOwnerId()) ? 0 : 1;
			}
			if (pEntity && !saved.count(id) && !remote.count(id) && (!pLocal || id != pLocal->GetEntityId())
				&& !pFramework->GetIGameRulesSystem()->HaveGameRules(pEntity->GetClass()->GetName()))
			{
				gEnv->pEntitySystem->RemoveEntity(id);
				s_removing.insert(id);
				++removed;
			}
		}
		CryLogAlways("[CoopSave] kept through the load: %d entities, %d of them things (%d the save's, %d owned by nobody)",
			(int)s_keep.flagged.size(), keptItems, keptItemsSaved, keptItemsUnowned);
		// what the load made (the save had it, the world no more): to the clients
		INetContext* pNet = pFramework->GetNetContext();
		IEntityItPtr pIt = gEnv->pEntitySystem->GetEntityIterator();
		pIt->MoveFirst();
		while (IEntity* pEntity = pIt->Next())
		{
			std::map<EntityId, IEntity*>::const_iterator b = s_keep.before.find(pEntity->GetId());
			if (b != s_keep.before.end() && b->second == pEntity)
				continue;
			IGameObject* pGO = pFramework->GetGameObject(pEntity->GetId());
			if (pGO && pNet && !pNet->IsBound(pEntity->GetId()) && pGO->BindToNetwork())
				++bound;
		}
		IActorIteratorPtr pActors = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pActors->Next())
		{
			CActor* pA = static_cast<CActor*>(pActor);
			const EntityId id = pActor->GetEntityId();
			// the AI: dead after the save and alive in it, or the other way
			std::map<EntityId, bool>::const_iterator was = s_keep.alive.find(id);
			if (!pActor->IsPlayer() && was != s_keep.alive.end() && CoopAI::IsNetBound(id))
			{
				const bool now = pActor->GetHealth() > 0;
				IEntity* pEntity = pActor->GetEntity();
				if (now && !was->second)
				{
					pA->GetGameObject()->InvokeRMI(CActor::ClRevive(), CActor::ReviveParams(pEntity->GetWorldPos(), pEntity->GetWorldRotation(), 0),
						eRMI_ToAllClients | eRMI_NoLocalCalls);
					++revived;
				}
				else if (!now && was->second)
				{
					pA->GetGameObject()->InvokeRMI(CActor::ClSimpleKill(), CActor::NoParams(), eRMI_ToAllClients | eRMI_NoLocalCalls);
					++killed;
				}
			}
			// what everybody holds that the load made anew: picked up again
			if (IInventory* pInv = pActor->GetInventory())
				for (int k = 0; k < pInv->GetCount(); ++k)
				{
					const EntityId item = pInv->GetItem(k);
					IEntity* pItem = gEnv->pEntitySystem->GetEntity(item);
					std::map<EntityId, IEntity*>::const_iterator b = s_keep.before.find(item);
					if (pItem && (b == s_keep.before.end() || b->second != pItem))
					{
						CoopAI::QueuePickup(id, item);
						++pickups;
					}
				}
		}
		// the players' AI objects (the soldiers' targets) on: a checkpoint
		// saved with a friend in the game has his switched off (the game is
		// saved with the friends' AI objects off a moment, QuietRemotePlayers),
		// and the load put it back off. The soldiers then never saw him again:
		// the autotester's companion stood among a convoy's soldiers who did not
		// shoot, it fought them and did not revive the host (2026-10-15)
		int aiOn = 0;
		pActors = pFramework->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pActors->Next())
		{
			IAIObject* pAI = pActor->IsPlayer() ? pActor->GetEntity()->GetAI() : 0;
			if (pAI && !pAI->IsEnabled() && pActor->GetHealth() > 0 && !static_cast<CActor*>(pActor)->GetSpectatorMode())
			{
				pAI->Event(AIEVENT_ENABLE, 0);
				++aiOn;
				CryLogAlways("[CoopSave] %s was no target for the soldiers after the load (his AI object as saved): a target again", pActor->GetEntity()->GetName());
			}
		}
		// the host is where the load put him, alive: on the clients too (they
		// had him lying where he went down)
		if (pLocal && pLocal->GetHealth() > 0)
		{
			IEntity* pEntity = pLocal->GetEntity();
			CActor* pA = static_cast<CActor*>(pLocal);
			const int team = pRules ? pRules->GetTeam(pLocal->GetEntityId()) : 0;
			IVehicle* pVehicle = pLocal->GetLinkedVehicle();
			IVehicleSeat* pSeat = pVehicle ? pVehicle->GetSeatForPassenger(pLocal->GetEntityId()) : 0;
			// (in his vehicle's seat: a revive on the ground would take him out of it there.
			// Alive in the same seat as before the load: nothing to tell. A revive
			// there dropped him out of the vehicle in the clients' games for good -
			// CActor::Revive clears the actor's vehicle link and the seat, still
			// holding him, refuses to take him again; the AI companion then never
			// got into the tank with the host again, the user's game of 2026-11-02.
			// testing: COOP_TEST_OLD_REVIVE=1 in the environment revives him there)
			if (pSeat && s_keep.hostVehicle == pVehicle->GetEntityId() && s_keep.hostSeat == (int)pSeat->GetSeatId() && !getenv("COOP_TEST_OLD_REVIVE"))
			{
				// (his health as loaded: the revive sent it)
				pA->GetGameObject()->ChangedNetworkState(CPlayer::ASPECT_HEALTH);
				CryLogAlways("[CoopSave] the host stays in his seat of %s through the load: the clients keep him there", pVehicle->GetEntity()->GetName());
			}
			else if (pSeat)
				pA->GetGameObject()->InvokeRMI(CActor::ClReviveInVehicle(), CActor::ReviveInVehicleParams(pVehicle->GetEntityId(), pSeat->GetSeatId(), team),
					eRMI_ToAllClients | eRMI_NoLocalCalls);
			else
				pA->GetGameObject()->InvokeRMI(CActor::ClRevive(), CActor::ReviveParams(pEntity->GetWorldPos(), pEntity->GetWorldRotation(), team),
					eRMI_ToAllClients | eRMI_NoLocalCalls);
		}
		RearmAfterLoad();
		// the world as the friends would get it joining now
		for (size_t i = 0; i < s_keep.channels.size(); ++i)
		{
			CoopAI::ResyncChannel(s_keep.channels[i]);
			if (pRules)
			{
				pRules->CoopSendObjectives(s_keep.channels[i]);
				// (an AI companion forgets which vehicles were destroyed since)
				pRules->CoopSendSync(16, 4, 0, "", "", 0, 0.0f, s_keep.channels[i]);
			}
			CoopAI::QueueObjectiveResend(s_keep.channels[i]);
		}
		CryLogAlways("[CoopSave] the friends' games follow the load: %d removed (made after the save), %d made again, %d soldiers back, %d dead, %d things picked up again",
			removed, bound, revived, killed, pickups);
	}
	const float LOAD_TIMEOUT = 180.0f;

	struct SEntry
	{
		string campaign, name, level, checkpoint, host;
		unsigned int localStamp, cloudStamp;
		bool cloudOwn, cloudPrevious;
		SEntry() : localStamp(0), cloudStamp(0), cloudOwn(false), cloudPrevious(false) {}
		unsigned int Stamp() const { return localStamp > cloudStamp ? localStamp : cloudStamp; }
	};

	void Merge(const std::vector<SProgress>& local, const std::vector<CoopCloud::SCampaign>& cloud, std::vector<SEntry>& out)
	{
		out.clear();
		for (size_t i = 0; i < local.size(); ++i)
		{
			SEntry e;
			e.campaign = local[i].campaign;
			e.name = local[i].name;
			e.level = local[i].level;
			e.checkpoint = local[i].checkpoint;
			e.host = local[i].hostname;
			e.localStamp = local[i].stamp;
			out.push_back(e);
		}
		for (size_t i = 0; i < cloud.size(); ++i)
		{
			const CoopCloud::SCampaign& c = cloud[i];
			SEntry* pEntry = 0;
			for (size_t j = 0; j < out.size() && !pEntry; ++j)
				if (out[j].campaign == c.id)
					pEntry = &out[j];
			if (!pEntry)
			{
				out.push_back(SEntry());
				pEntry = &out.back();
				pEntry->campaign = c.id;
			}
			pEntry->cloudStamp = c.stamp;
			pEntry->cloudOwn = c.own;
			pEntry->cloudPrevious = c.hasPrevious;
			if (c.stamp >= pEntry->localStamp)
			{
				pEntry->name = c.name;
				pEntry->level = c.level;
				pEntry->checkpoint = c.checkpoint;
				pEntry->host = c.host;
			}
		}
		for (size_t i = 0; i < out.size(); ++i)
			for (size_t j = i + 1; j < out.size(); ++j)
				if (out[j].Stamp() > out[i].Stamp())
					std::swap(out[i], out[j]);
	}

	string Describe(const SEntry& e, int number)
	{
		char when[32] = "?";
		const time_t t = (time_t)e.Stamp();
		if (t)
			strftime(when, sizeof(when), "%Y-%m-%d %H:%M", localtime(&t));
		string where;
		if (e.localStamp && e.cloudStamp)
			where = e.cloudStamp > e.localStamp ? "this PC, newer in the cloud" : "this PC and the cloud";
		else if (e.localStamp)
			where = "this PC";
		else
			where = e.cloudOwn ? string("the cloud") : "the cloud, hosted by " + e.host;
		string text;
		text.Format("%d. \"%s\" - %s, checkpoint %s, %s (%s)", number, e.name.c_str(), e.level.c_str(), e.checkpoint.c_str(), when, where.c_str());
		return text;
	}

	enum EContinueState { eCS_None, eCS_Listing, eCS_Downloading };
	EContinueState s_contState = eCS_None;
	bool s_contListOnly = false;        // coop_campaigns: print the list only
	bool s_contForMenu = false;         // the co-op menu's list: not printed
	bool s_menuListReady = false;

	// a message for the player: the console, and the co-op menu's status line
	void Status(const char* text)
	{
		CoopText::Say("[CoopSave] %s", text);
		s_menuStatus = text;
	}
	bool s_contDelete = false;          // coop_campaign_delete
	string s_contArg;                   // the campaign asked for ("": the newest)
	bool s_contPrev = false;
	float s_contSince = 0.0f;
	SEntry s_contEntry;
	std::vector<SEntry> s_contList;

	void HostCheckpoint(const SProgress& progress)
	{
		CryLogAlways("[CoopSave] continuing campaign \"%s\": %s, checkpoint %s (saved %s)", progress.name.c_str(), progress.level.c_str(),
			progress.checkpoint.c_str(), progress.time.c_str());
		s_load = progress;
		s_loadState = eLS_WaitMap;
		s_loadWait = 0.0f;
		s_campaign = progress.campaign;
		s_campaignName = progress.name;
		s_lastSave = progress.save;
		// a checkpoint of the level that runs here: loaded into it, as single
		// player's quick load does (no level load; the friends are told and
		// join again, the load disconnects everybody but the host)
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		s_loadInPlace = s_pLoadInPlace && s_pLoadInPlace->GetIVal() && gEnv->bServer && CoopAI::IsCoopSession() && pFramework->IsGameStarted()
			&& !s_readyLevel.empty() && !stricmp(s_readyLevel.c_str(), progress.level.c_str());
		if (s_loadInPlace)
		{
			CryLogAlways("[CoopSave] %s runs already: the checkpoint is loaded into it (no level load)", progress.level.c_str());
			s_loadState = eLS_WaitLevel;
			return;
		}
		gEnv->pConsole->ExecuteString("exec coop_settings.cfg");
		string cmd;
		cmd.Format("map multiplayer/tia/coop_%s %s", progress.level.c_str(), CoopAI::MapOptions());
		CoopRelay::RestartGame(cmd.c_str());
	}

	// the checkpoint of the chosen campaign on this PC (and hosted)
	void ContinueLocal(const SEntry& e, bool prev)
	{
		SProgress p;
		if (!ReadProgress(CampaignFile(e.campaign, prev ? "progress_prev.txt" : "progress.txt"), p))
		{
			const char* text = prev ? "This campaign has no previous checkpoint on this PC" : "The campaign's checkpoint is missing on this PC";
			TellHost(text);
			s_menuStatus = text;
			return;
		}
		p.campaign = e.campaign;
		s_loadPrevious = prev;
		HostCheckpoint(p);
	}

	// The previous checkpoint, once loaded, is the campaign's current one: the
	// user (2026-10-21) loaded it from the co-op menu, and when everybody went
	// down later the game went back to the newer one, as progress.txt still
	// named it. Its progress and the newer one's change places (the newer is
	// its previous now, gone with the next checkpoint saved: that goes to the
	// newer's savegame slot); its stamp is now, so that the cloud's copy and
	// the campaign list take it as the newest; the cloud gets it as its last.
	void MakeLoadedCurrent()
	{
		const string cur = CampaignFile(s_campaign, "progress.txt"), prev = CampaignFile(s_campaign, "progress_prev.txt");
		SProgress newer, loaded;
		const bool haveNewer = ReadProgress(cur, newer);
		if (!ReadProgress(prev, loaded) || stricmp(loaded.save.c_str(), s_load.save.c_str()))
		{
			CryLogAlways("[CoopSave] the previous checkpoint was loaded, but progress_prev.txt %s: the current checkpoint stays",
				loaded.save.empty() ? "is gone" : "names another savegame");
			return;
		}
		loaded.campaign = s_campaign;
		loaded.stamp = (unsigned int)time(0);
		// (both written to new files first, then moved over the old ones,
		// the current first: a write that fails leaves the files as they
		// were, never both naming the newer one, the review)
		const string curTmp = cur + ".tmp", prevTmp = prev + ".tmp";
		newer.campaign = s_campaign;
		if (!WriteProgress(curTmp, loaded) || (haveNewer && !WriteProgress(prevTmp, newer))
			|| !MoveFileExA(curTmp.c_str(), cur.c_str(), MOVEFILE_REPLACE_EXISTING))
		{
			DeleteFileA(curTmp.c_str());
			DeleteFileA(prevTmp.c_str());
			CryLogAlways("[CoopSave] the previous checkpoint was loaded, but its progress could not be written: the current checkpoint stays");
			return;
		}
		// (the second one checked too: else both files named the one loaded
		// and the newer one was in neither, the review)
		if (haveNewer && !MoveFileExA(prevTmp.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING)
			&& !MoveFileExA(prevTmp.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING))
		{
			DeleteFileA(prevTmp.c_str());
			if (!WriteProgress(prev, newer))
				CryLogAlways("[CoopSave] the newer checkpoint (%s) could not be kept as the previous one", newer.checkpoint.c_str());
		}
		else if (!haveNewer)
			DeleteFileA(prev.c_str());
		s_prevNewerAt = -100.0f;
		s_lastSave = loaded.save;
		CryLogAlways("[CoopSave] checkpoint %s (saved %s) is the campaign's current checkpoint now; the newer one (%s) is its previous", loaded.checkpoint.c_str(),
			loaded.time.c_str(), haveNewer ? newer.checkpoint.c_str() : "none");
		if (CoopCloud::Enabled())
		{
			// (its own savegame file: the last one saved here is the other slot)
			s_lastEngineFile.clear();
			UploadCheckpoint(loaded);
		}
	}

	// a downloaded checkpoint: stored as the campaign's newest on this PC
	bool ApplyDownload(const SEntry& e, const std::vector<char>& blob, bool prev)
	{
		unsigned int version = 0, plen = 0, slen = 0;
		if (blob.size() < 16 || memcmp(&blob[0], "CCSV", 4))
			return false;
		memcpy(&version, &blob[4], 4);
		memcpy(&plen, &blob[8], 4);
		if (12 + (size_t)plen + 4 > blob.size())
			return false;
		memcpy(&slen, &blob[12 + plen], 4);
		if (12 + (size_t)plen + 4 + slen != blob.size())
			return false;
		SProgress p;
		ParseProgress(string(&blob[12], plen), p);
		if (p.save.empty() || p.level.empty() || !CoopSave::IsCoopSaveName(p.save.c_str()))
			return false;
		p.campaign = e.campaign;
		const string savePath = EngineSavePath(p.save);
		if (!WriteFile(savePath, &blob[16 + plen], slen))
		{
			CryLogAlways("[CoopCloud] cannot write %s", savePath.c_str());
			return false;
		}
		MakeDirs(e.campaign);
		const string cur = CampaignFile(e.campaign, "progress.txt");
		if (!prev)
			MoveFileExA(cur.c_str(), CampaignFile(e.campaign, "progress_prev.txt").c_str(), MOVEFILE_REPLACE_EXISTING);
		WriteProgress(prev ? CampaignFile(e.campaign, "progress_prev.txt") : cur, p);
		CryLogAlways("[CoopCloud] checkpoint %s of campaign \"%s\" downloaded (%d KB)", p.checkpoint.c_str(), p.name.c_str(), (int)(blob.size() / 1024));
		return true;
	}

	void StartListing(bool listOnly, bool remove, const string& arg, bool prev, bool forMenu = false)
	{
		ImportLegacy();
		s_contForMenu = forMenu;
		if (forMenu)
			s_menuListReady = false;
		else
			s_menuStatus.clear();
		s_contListOnly = listOnly;
		s_contDelete = remove;
		s_contArg = arg;
		s_contPrev = prev;
		s_contSince = gEnv->pTimer->GetAsyncCurTime();
		s_contState = eCS_Listing;
		if (CoopCloud::Enabled())
		{
			CoopText::Say("[CoopSave] looking for the campaigns (this PC and the cloud)...");
			CoopCloud::RequestList();
		}
	}

	// the campaign asked for: a number of the list, its name or its id
	const SEntry* Pick(const std::vector<SEntry>& list, const string& arg)
	{
		if (list.empty())
			return 0;
		if (arg.empty())
			return &list[0];
		const int number = atoi(arg.c_str());
		if (number >= 1 && number <= (int)list.size() && string().Format("%d", number) == arg)
			return &list[number - 1];
		for (size_t i = 0; i < list.size(); ++i)
			if (!stricmp(list[i].name.c_str(), arg.c_str()) || !stricmp(list[i].campaign.c_str(), arg.c_str()))
				return &list[i];
		return 0;
	}

	void DeleteCampaign(const SEntry& e)
	{
		if (e.localStamp)
		{
			for (int slot = 0; slot < 2; ++slot)
			{
				string save;
				save.Format("coop_checkpoint_%s_%c%s", e.campaign.c_str(), 'a' + slot, SAVE_EXT);
				const string path = EngineSavePath(save);
				DeleteFileA(path.c_str());
				DeleteFileA((path.substr(0, path.length() - strlen(SAVE_EXT)) + ".xml").c_str());
			}
			DeleteFileA(CampaignFile(e.campaign, "progress.txt").c_str());
			DeleteFileA(CampaignFile(e.campaign, "progress_prev.txt").c_str());
			RemoveDirectoryA(CampaignFile(e.campaign, "").c_str());
		}
		if (e.cloudStamp)
			CoopCloud::RequestDelete(e.campaign);
		string text;
		text.Format("Campaign \"%s\" deleted%s", e.name.c_str(), e.cloudStamp ? (e.cloudOwn ? " (also from the cloud)" : " (and off your cloud list)") : "");
		Status(text.c_str());
		if (e.campaign == s_campaign)
			s_campaign.clear();
	}

	void UpdateContinue()
	{
		if (s_contState == eCS_Listing)
		{
			std::vector<CoopCloud::SCampaign> cloud;
			const CoopCloud::EStatus status = CoopCloud::Enabled() ? CoopCloud::ListStatus(&cloud) : CoopCloud::eS_Failed;
			const bool timedOut = gEnv->pTimer->GetAsyncCurTime() - s_contSince > 8.0f;
			if (status == CoopCloud::eS_Busy && !timedOut)
				return;
			s_contState = eCS_None;
			{
				// (gone before the level loads, which ContinueLocal does in this
				// call: once one of them was found damaged after that load and the
				// host crashed freeing it, 2026-10-15)
				std::vector<SProgress> local;
				ListLocal(local);
				Merge(local, cloud, s_contList);
			}
			std::vector<CoopCloud::SCampaign>().swap(cloud);
			if (s_contListOnly && s_contForMenu)
			{
				s_menuListReady = true;
				return;
			}
			if (s_contListOnly)
			{
				if (s_contList.empty())
					CoopText::Say("No co-op campaigns yet. Start one with: coop_host");
				for (size_t i = 0; i < s_contList.size(); ++i)
					CoopText::Say("%s", Describe(s_contList[i], (int)i + 1).c_str());
				if (status != CoopCloud::eS_Done && CoopCloud::Enabled())
					CoopText::Say("(the cloud did not answer: campaigns on this PC only)");
				return;
			}
			const SEntry* pEntry = Pick(s_contList, s_contArg);
			if (!pEntry)
			{
				Status(s_contList.empty() ? "No saved co-op progress. Start a new game with: coop_host"
					: "No such campaign (coop_campaigns lists them)");
				return;
			}
			s_contEntry = *pEntry;
			if (s_contDelete)
			{
				DeleteCampaign(s_contEntry);
				return;
			}
			const bool cloudNewer = s_contEntry.cloudStamp > s_contEntry.localStamp && (!s_contPrev || s_contEntry.cloudPrevious);
			if (cloudNewer)
			{
				Status("Downloading the campaign's checkpoint from the cloud...");
				CoopCloud::RequestDownload(s_contEntry.campaign, s_contPrev ? 1 : 0);
				s_contState = eCS_Downloading;
				return;
			}
			ContinueLocal(s_contEntry, s_contPrev);
		}
		else if (s_contState == eCS_Downloading)
		{
			std::vector<char> blob;
			const CoopCloud::EStatus status = CoopCloud::DownloadStatus(&blob);
			if (status == CoopCloud::eS_Busy)
				return;
			s_contState = eCS_None;
			if (status == CoopCloud::eS_Done && ApplyDownload(s_contEntry, blob, s_contPrev))
				ContinueLocal(s_contEntry, s_contPrev);
			else if (s_contEntry.localStamp)
			{
				Status("The cloud's checkpoint is not available: continuing from the one on this PC");
				ContinueLocal(s_contEntry, s_contPrev);
			}
			else
				Status("The campaign could not be downloaded");
		}
	}

	// A vehicle seat keeps the passenger it was saved with even when that
	// player is not in the game: the other players' entities are not in the
	// save, the seat's passenger id is. The next load of a checkpoint then
	// asks that passenger for his health and crashes on the missing actor
	// (CryAction CVehicleSeat::Serialize; the user's game 2026-10-13: the
	// companion saved in the host's car, everybody down before it joined).
	// Such seats are freed before and after every load
	void FreeAbsentSeats(const char* when)
	{
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		IActorSystem* pActors = pFramework->GetIActorSystem();
		IVehicleSystem* pVehicles = pFramework->GetIVehicleSystem();
		if (!pActors || !pVehicles)
			return;
		IVehicleIteratorPtr pIt = pVehicles->CreateVehicleIterator();
		while (IVehicle* pVehicle = pIt->Next())
		{
			for (TVehicleSeatId id = 1; id <= (TVehicleSeatId)pVehicle->GetSeatCount(); ++id)
			{
				IVehicleSeat* pSeat = pVehicle->GetSeatById(id);
				const EntityId passenger = pSeat ? pSeat->GetPassenger(true) : 0;
				if (!passenger)
					continue;
				// (a player the save has in the seat who is not in it now - the
				// seats were emptied before the load, the load wrote his id back:
				// CVehicleSeat::Enter refuses him then, thinking him seated)
				IActor* pPassenger = pActors->GetActor(passenger);
				if (pPassenger && !(pPassenger->IsPlayer() && pPassenger->GetLinkedVehicle() != pVehicle))
					continue;
				pSeat->Exit(false, true);
				CryLogAlways("[CoopSave] %s: seat %s of %s held a passenger who is not in the game (id %u): %s", when, pSeat->GetSeatName(),
					pVehicle->GetEntity()->GetName(), passenger, pSeat->GetPassenger(true) ? "NOT FREED" : "freed");
			}
		}
	}

	void LoadNow()
	{
		IGameFramework* pFramework = g_pGame->GetIGameFramework();
		s_loadState = eLS_Loading;
		CryLogAlways("[CoopSave] loading %s (%s, checkpoint %s)", s_load.save.c_str(), s_load.level.c_str(), s_load.checkpoint.c_str());
		pFramework->AllowLoad(true);
		bool ok;
		int limitRestored;
		bool checked = false;
		{
			SQuietAILog quiet;
			const bool mp = gEnv->bMultiplayer;
			gEnv->bMultiplayer = false;
			NetLoadBegin();
			ICVar* pLoadIds = gEnv->pConsole->GetCVar("coop_load_ids");
			s_loadIds = pLoadIds && pLoadIds->GetIVal() != 0;
			string protectedNames;
			if (s_loadIds && ProtectedSlotTaken(s_load.save, protectedNames))
			{
				s_loadIds = false;
				CryLogAlways("[CoopSave] a player or what one carries holds the slot of a saved id:%s: this load keeps them and does not get the save's ids right (the soldiers are armed again after it)",
					protectedNames.c_str());
			}
			if (s_loadIds)
				PrepareSavedIds(s_load.save);
			// (the physics guard on from here: an event pumped during or right
			// after CryAction's load can name an entity the load deleted; at
			// the load's end its list of the living is made anew; the review,
			// 2026-10-16)
			CoopAI::GuardPhysicsEvents(30.0f);
			const bool keep = s_loadKeepClients && KeepBegin();
			FreeAbsentSeats("before the load");
			// (the things in the players' hands: let go of before the load
			// puts everything back)
			CoopProps::BeforeLoad();
			s_perceptionDropped = 0;
			// (-1: testing, the load as before the check: it crashes again)
			checked = (!s_pLoadAIReset || s_pLoadAIReset->GetIVal() >= 0) && PatchPerception(true);
			// (testing: the soldiers' guns before and right after CryAction's load)
			ICVar* pRearmTrace = gEnv->pConsole->GetCVar("coop_test_rearm_trace");
			if (pRearmTrace && pRearmTrace->GetIVal())
				CryLogAlways("[CoopTest] before LoadGame: %d soldiers not armed", RearmSoldiers(true));
			const DWORD t0 = GetTickCount();
			s_loadedSaveDone = false;
			ok = pFramework->LoadGame(s_load.save.c_str(), true, true);
			CryLogAlways("[CoopSave] the saved game took %.1f s to load", (GetTickCount() - t0) / 1000.0f);
			if (pRearmTrace && pRearmTrace->GetIVal())
				CryLogAlways("[CoopTest] right after LoadGame: %d soldiers not armed", RearmSoldiers(true));
			ICVar* pLoadExtra = gEnv->pConsole->GetCVar("coop_test_load_extra");
			if (pLoadExtra && pLoadExtra->GetIVal())
				LogEntitiesOutsideSave(s_load.save);
			if (checked && !PatchPerception(false))
				CryLogAlways("[CoopSave] the AI's perception reading could not be put back");
			s_savedSlots.clear();
			s_saveSlots.clear();
			s_saveIdBySlot.clear();
			s_protected.clear();
			FreeAbsentSeats("after the load");
			KeepEnd();
			limitRestored = NetLoadEnd();
			// (the limit was never lowered)
			if (keep)
				limitRestored = 1;
			gEnv->bMultiplayer = mp;
		}
		s_loadState = eLS_None;
		// the level's own start is not a checkpoint any more
		s_levelStartSaved = true;
		s_pending = false;
		if (!ok)
		{
			TellHost("The saved game could not be loaded: the level starts from the beginning");
			s_levelStartSaved = false;
			return;
		}
		if (!limitRestored)
			TellHost("Friends may not be able to join this game: if they cannot, host it again with coop_continue");
		// saved with other players in the campaign: an AI that saw one of them
		// (a soldier, a vehicle) keeps that in its perception, the save keeps
		// it, and the player is not in the save: it comes back as an empty
		// entry and the AI system crashes on that AI's first update (at once,
		// or when it wakes). Turning their AI off before saving
		// (QuietRemotePlayers) reaches only the AI updated meanwhile (not a
		// vehicle whose crew died). The load leaves those entries out
		// (PatchPerception) and the AI goes on as saved; only where that check
		// could not be made (another CryAISystem.dll) it starts afresh (the
		// soldiers where they were saved, their alarm forgotten, the crewed AI
		// vehicles stopped)
		const int reset = s_pLoadAIReset ? s_pLoadAIReset->GetIVal() : 1;
		if (s_load.players.size() > 1 && (reset >= 2 || (reset == 1 && !checked)))
		{
			CryLogAlways("[CoopSave] a checkpoint of a campaign with %d players: the AI starts afresh (%s)", (int)s_load.players.size(),
				reset >= 2 ? "coop_load_ai_reset 2" : "the AI's perception could not be checked during the load: another CryAISystem.dll");
			gEnv->pAISystem->Reset(IAISystem::RESET_ENTER_GAME);
		}
		else if (checked)
			CryLogAlways("[CoopSave] the AI goes on as saved: %d of its perceived targets were not in the game, left out", s_perceptionDropped);
		// whoever hosts now gets his own equipment (the save has the one of
		// the player who hosted then, who gets his back when he joins)
		std::map<string, CoopAI::SInventory> carry = s_load.players;
		if (IActor* pHost = pFramework->GetClientActor())
		{
			const string key = CoopAI::PlayerKey(pHost);
			std::map<string, CoopAI::SInventory>::iterator own = carry.find(key);
			if (key != s_load.host && own != carry.end())
			{
				CoopAI::GiveInventory(pHost, own->second, true);
				CryLogAlways("[CoopSave] %s hosts this time: his own equipment (%d items)", pHost->GetEntity()->GetName(), (int)own->second.items.size());
			}
			else
			{
				// The weapon he dropped when he went down is in his hands in
				// the save; loaded into the running level the save went into
				// the things he had then, and at times they were never picked
				// up again: owned by nobody in his inventory (his rifles seen
				// from the side, invisible, no reload, no accessories), or not
				// there at all (nothing in his hands). The next revive gave
				// back what that showed (no accessories). Not as he had it at
				// the checkpoint: his equipment of the checkpoint again
				// (his own record; none: the one of who hosted then, which the
				// save gave him)
				const CoopAI::SInventory* pRec = 0;
				if (own != carry.end())
					pRec = &own->second;
				else
				{
					std::map<string, CoopAI::SInventory>::const_iterator then = s_load.players.find(s_load.host);
					if (then != s_load.players.end())
						pRec = &then->second;
				}
				const string diff = pRec ? EquipmentDiff(pHost, *pRec) : string();
				if (!pRec)
					CryLogAlways("[CoopSave] after the load: no equipment of the checkpoint for %s to compare", pHost->GetEntity()->GetName());
				else if (!diff.empty())
				{
					CoopAI::GiveInventory(pHost, *pRec, true);
					CryLogAlways("[CoopSave] after the load %s's things were not as at the checkpoint (%s): his equipment of the checkpoint again (%d items)",
						pHost->GetEntity()->GetName(), diff.c_str(), (int)pRec->items.size());
				}
				else
					CryLogAlways("[CoopSave] after the load %s has his equipment of the checkpoint (%d items)", pHost->GetEntity()->GetName(), (int)pRec->items.size());
			}
			if (own != carry.end())
				carry.erase(own);
		}
		CoopAI::SetInventoryCarry(s_load.level.c_str(), carry);
		CoopAI::OnGameLoaded(s_keep.on);
		// (with the friends kept, after their games follow: KeepResync)
		if (!s_keep.on)
			RearmAfterLoad();
		if (s_keep.on)
		{
			// the friends back at their places of the checkpoint, with what
			// they had there (as the host), before the places are renewed
			CGameRules* pRules = g_pGame->GetGameRules();
			if (IScriptTable* pScript = pRules ? pRules->GetEntity()->GetScriptTable() : 0)
				Script::CallMethod(pScript, "CoopTeamToCheckpoint");
			KeepResync();
			s_keep = SKeep();
		}
		// what the save has, from its own list: the world has more now (the
		// soldiers' equipment just given again), and a later load into the
		// running level kept those as the save's things, ~1100 more each time
		// (the autotester's count and the review, 2026-10-15)
		{
			std::vector<EntityId> ids;
			// (coop_test_load_world_ids 1: the world's ids as before, for comparing)
			ICVar* pWorldIds = gEnv->pConsole->GetCVar("coop_test_load_world_ids");
			if (!(pWorldIds && pWorldIds->GetIVal()) && ReadSavedIds(s_load.save, ids))
			{
				std::set<EntityId>& saved = s_savedIds[s_load.save];
				saved.clear();
				saved.insert(ids.begin(), ids.end());
			}
			else
				CaptureSaveableIds(s_load.save);
		}
		CoopText::Say("[CoopSave] progress loaded: %s, checkpoint %s (saved %s)", s_load.level.c_str(), s_load.checkpoint.c_str(), s_load.time.c_str());
		// saved by the mod before 2026-11-04 (the savegame has no mark): its
		// checkpoint node's SaveDone (an objective, a dialog, Fleet's lift...)
		// never came and is not in the save; it comes now, as when the
		// checkpoint was reached. The campaign's checkpoint before it too when
		// that one is older, of this level and also saved so: an F5 save
		// ("manual") after Mine_04 or Fleet_07 lacks their chains as well
		s_resendSaveDone.clear();
		if (!s_loadedSaveDone && !OldSaveDone())
		{
			// (the campaign's other checkpoint: the one whose savegame is not
			// the loaded one; when the previous one was loaded, the newer)
			SProgress a, b, other;
			if (!s_campaign.empty())
			{
				const bool haveA = ReadProgress(CampaignFile(s_campaign, "progress.txt"), a);
				const bool haveB = ReadProgress(CampaignFile(s_campaign, "progress_prev.txt"), b);
				if (haveB && stricmp(b.save.c_str(), s_load.save.c_str()))
					other = b;
				else if (haveA && stricmp(a.save.c_str(), s_load.save.c_str()))
					other = a;
			}
			if (!other.save.empty() && stricmp(other.save.c_str(), s_load.save.c_str()) && !other.saveDone
				&& !stricmp(other.level.c_str(), s_load.level.c_str()) && other.stamp && other.stamp < s_load.stamp
				&& stricmp(other.checkpoint.c_str(), s_load.checkpoint.c_str()))
				s_resendSaveDone.push_back(other.checkpoint);
			s_resendSaveDone.push_back(s_load.checkpoint);
			CryLogAlways("[CoopSave] the savegame is of the mod before 2026-11-04 (no SaveDone mark): checkpoint %s%s%s gets its SaveDone in a moment",
				s_load.checkpoint.c_str(), s_resendSaveDone.size() > 1 ? ", and the one before it, " : "", s_resendSaveDone.size() > 1 ? s_resendSaveDone[0].c_str() : "");
		}
		s_resendSaveDoneAt = gEnv->pTimer->GetAsyncTime() + CTimeValue(1.0f);
		s_worldSave = s_load.save;
		if (s_loadPrevious)
		{
			s_loadPrevious = false;
			MakeLoadedCurrent();
		}
		// (the world settles: see Settle)
		s_settleUntil = gEnv->pTimer->GetAsyncCurTime() + 10.0f;
		// while the world settles no player is hurt by things falling on him
		// (the gamerules' ProcessActorDamage reads coop_load_shield): the
		// user's manual save lies by a hut the load brings down again, a piece
		// of it killed the host (collision 4070, the autotester's load-stress,
		// 2026-10-16); 5 s were too few, a piece flying at 75 m/s killed the
		// companion later (the same day)
		if (ICVar* pShield = gEnv->pConsole->GetCVar("coop_load_shield"))
			pShield->Set(1);
		s_shieldUntil = s_settleUntil;
		CoopAI::GuardPhysicsEvents(10.0f);
		s_sweepFrames = 0;
		s_sweepAt = 0.0f;
		s_settleTold.clear();
		s_settleSlowed = 0;
		// (and the first 30 s after it, Update: whatever the load puts back late)
		ResyncNoMove("after the load");
		s_noMoveCheckUntil = gEnv->pTimer->GetAsyncCurTime() + 30.0f;
		s_colliderCheckUntil = gEnv->pTimer->GetAsyncCurTime() + 10.0f;
		s_colliderTries = 0;
		ResyncCollider();
		// where the team goes back to when everybody is down
		CoopRevive::OnCheckpoint("loaded");
	}

	// a new campaign on this level (short name)
	void HostNew(const char* level, const string& name)
	{
		ImportLegacy();
		StartCampaign(name);
		s_loadState = eLS_None;
		s_contState = eCS_None;
		s_menuStatus.clear();
		gEnv->pConsole->ExecuteString("exec coop_settings.cfg");
		string cmd;
		cmd.Format("map multiplayer/tia/coop_%s %s", level, CoopAI::MapOptions());
		CoopRelay::RestartGame(cmd.c_str());
	}

	// coop_host [level] [campaign name]: a new campaign
	void CmdHost(IConsoleCmdArgs* pArgs)
	{
		CoopHeap::Check("coop_host");
		const char* level = LEVELS[0];
		int first = 1;
		if (pArgs->GetArgCount() > 1)
		{
			const char* arg = pArgs->GetArg(1);
			const int number = atoi(arg);
			for (int i = 0; i < 11; ++i)
				if (number == i + 1 || !stricmp(arg, LEVELS[i]))
				{
					level = LEVELS[i];
					first = 2;
				}
		}
		string name;
		for (int i = first; i < pArgs->GetArgCount(); ++i)
			name += (name.empty() ? "" : " ") + string(pArgs->GetArg(i));
		HostNew(level, name);
	}

	// coop_continue [campaign] [prev]
	void CmdContinue(IConsoleCmdArgs* pArgs)
	{
		string arg;
		bool prev = false;
		for (int i = 1; i < pArgs->GetArgCount(); ++i)
		{
			if (!stricmp(pArgs->GetArg(i), "prev"))
				prev = true;
			else
				arg += (arg.empty() ? "" : " ") + string(pArgs->GetArg(i));
		}
		StartListing(false, false, arg, prev);
	}

	// coop_load [prev]: the host goes back to the last checkpoint of the
	// campaign he plays; the friends join again by themselves
	void CmdLoad(IConsoleCmdArgs* pArgs)
	{
		CoopSave::LoadCheckpoint(pArgs->GetArgCount() > 1 && !stricmp(pArgs->GetArg(1), "prev"));
	}

	// testing: the soldiers' guns checked now, as after a load
	void CmdTestRearm(IConsoleCmdArgs* pArgs)
	{
		// (coop_test_rearm check: only which and why)
		const bool check = pArgs->GetArgCount() > 1 && !stricmp(pArgs->GetArg(1), "check");
		CryLogAlways("[CoopTest] coop_test_rearm%s: %d soldiers %s", check ? " check" : "", RearmSoldiers(check), check ? "not armed as saved" : "given their equipment again");
		// (what it removed is gone by the next frame: a later load must not
		// take things of the save with those ids as gone)
		s_removing.clear();
	}

	// testing: coop_test_items: the things in the world by who has them
	void CmdTestItems(IConsoleCmdArgs* pArgs)
	{
		CryLogAlways("[CoopTest] items: %s", DescribeItems(CountItems()).c_str());
	}

	// testing: coop_test_gamekey <key name>: a key press in the game as the
	// keyboard would send it (f5, f9...)
	void CmdTestGameKey(IConsoleCmdArgs* pArgs)
	{
		if (pArgs->GetArgCount() < 2)
			return;
		SInputEvent event;
		event.deviceId = eDI_Keyboard;
		event.state = eIS_Pressed;
		event.keyName = pArgs->GetArg(1);
		CryLogAlways("[CoopTest] game key %s: %s", pArgs->GetArg(1), CoopSave::OnGameKey(event) ? "taken" : "not a save/load key");
	}

	void CmdCampaigns(IConsoleCmdArgs*)
	{
		StartListing(true, false, "", false);
	}

	void CmdDelete(IConsoleCmdArgs* pArgs)
	{
		string arg;
		for (int i = 1; i < pArgs->GetArgCount(); ++i)
			arg += (arg.empty() ? "" : " ") + string(pArgs->GetArg(i));
		if (arg.empty())
		{
			CoopText::Say("usage: coop_campaign_delete <number or name>   (see coop_campaigns)");
			return;
		}
		StartListing(false, true, arg, false);
	}

	void CmdSave(IConsoleCmdArgs*)
	{
		CoopSave::SaveNow();
	}

	// a campaign whose checkpoint's SaveDone never came (the mod before
	// 2026-11-04) and no load brings it: sent by hand (the host)
	void CmdResendSaveDone(IConsoleCmdArgs* pArgs)
	{
		if (!gEnv->bServer || pArgs->GetArgCount() < 2)
		{
			CoopText::Say("usage (the host): coop_resend_savedone <checkpoint name, e.g. Mine_04>");
			return;
		}
		const int sent = CoopFlowResendSaveDone(pArgs->GetArg(1));
		CoopText::Say("[CoopSave] SaveDone of checkpoint %s sent on: %d node(s)", pArgs->GetArg(1), sent);
	}
}

void CoopSave::Init()
{
	s_pLoadKeep = gEnv->pConsole->RegisterInt("coop_load_keep", 1, 0,
		"Crysis Coop: 1 = friends stay connected through a checkpoint loaded into the running level; 0 = they are disconnected and join again");
	// off by default: after such a load the AI companion could not join (its
	// break replay timed out: "%p times out", 2026-10-15); the soldiers are
	// armed again after every load instead (coop_load_rearm)
	// Off again by default (2026-10-15): the faithful load of the user's
	// campaign rebuilt three copies of a broken hut lying inside each other
	// (left by earlier loads: debris bound to the network survives a load
	// into the running level), they flew apart at 100 m/s, the companion's
	// join stalled for minutes on the breaking, and the loads into the running
	// level threw out a companion still joining. The soldiers are armed again
	// after every load either way (coop_load_rearm)
	gEnv->pConsole->RegisterInt("coop_load_ids", 0, 0, "Crysis Coop: 1 = a load gets the save's entity ids right (slots of things the save does not have freed first), 0 = CryAction alone (default; from a slot held by something else on, every entity gets the next one's data)");
	gEnv->pConsole->RegisterInt("coop_load_rearm", 1, 0, "Crysis Coop: 1 = after a load the soldiers whose guns are not theirs and ready get their equipment again, 0 = not (testing)");
	gEnv->pConsole->RegisterInt("coop_load_shield", 0, 0, "Crysis Coop: 1 for the first 10 s after a checkpoint load: things falling on a player do not hurt him (set by the mod)");
	gEnv->pConsole->RegisterInt("coop_test_load_world_ids", 0, 0, "Crysis Coop testing: 1 = after a load the world's entity ids count as the save's (as before 2026-10-16), not the save file's");
	gEnv->pConsole->RegisterInt("coop_test_rearm_keep_old", 0, 0, "Crysis Coop testing: 1 = soldiers given their equipment again after a load keep their old things in the world (as before 2026-10-16)");
	gEnv->pConsole->RegisterInt("coop_test_rearm_trace", 0, 0, "Crysis Coop testing: 1 = log how many soldiers are not armed as saved before and right after a load's LoadGame");
	gEnv->pConsole->RegisterInt("coop_test_load_extra", 0, 0, "Crysis Coop testing: 1 = log the entities right after a load's LoadGame that the save does not have");
	s_pLoadInPlace = gEnv->pConsole->RegisterInt("coop_load_inplace", 1, 0,
		"Crysis Coop: 1 = a checkpoint of the level that runs is loaded into it (no level load); 0 = the level is hosted again first");
	s_pLoadAIReset = gEnv->pConsole->RegisterInt("coop_load_ai_reset", 1, 0,
		"Crysis Coop: the AI after a checkpoint of a campaign with several players is loaded: 1 = as saved (it starts afresh only if what it perceived could not be checked), 0 = as saved always, 2 = it starts afresh (its alarm forgotten, the crewed AI vehicles stopped); -1 testing: as saved and unchecked");
	s_pCheckpoints = gEnv->pConsole->RegisterInt("coop_checkpoints", 1, 0,
		"Crysis Coop: 1 = the host saves the campaign progress at its checkpoints and at every level start (coop_continue)");
	// (the help in the game's language, as the console shows it)
	gEnv->pConsole->AddCommand("coop_host", CmdHost, 0,
		CoopText::ForConsole("Crysis Coop: host a new co-op campaign: coop_host [level] [campaign name]  (default: the first level)"));
	gEnv->pConsole->AddCommand("coop_continue", CmdContinue, 0,
		CoopText::ForConsole("Crysis Coop: host a co-op campaign from its last checkpoint: coop_continue [number or name] [prev]  (default: the newest)"));
	gEnv->pConsole->AddCommand("coop_test_gamekey", CmdTestGameKey, 0, "Crysis Coop testing: coop_test_gamekey <key>: the key pressed in the game");
	gEnv->pConsole->AddCommand("coop_test_items", CmdTestItems, 0, "Crysis Coop testing: coop_test_items logs the things in the world by who has them (held, orphans, nobody's)");
	gEnv->pConsole->AddCommand("coop_test_rearm", CmdTestRearm, 0, "Crysis Coop testing: the soldiers whose guns are not theirs and ready get their equipment again (as after a load)");
	gEnv->pConsole->AddCommand("coop_load", CmdLoad, 0,
		CoopText::ForConsole("Crysis Coop: the host goes back to the last checkpoint (coop_load prev: the one before); friends join again by themselves"));
	gEnv->pConsole->AddCommand("coop_campaigns", CmdCampaigns, 0, CoopText::ForConsole("Crysis Coop: the co-op campaigns on this PC and in the cloud"));
	gEnv->pConsole->AddCommand("coop_campaign_delete", CmdDelete, 0, CoopText::ForConsole("Crysis Coop: delete a co-op campaign: coop_campaign_delete <number or name>"));
	gEnv->pConsole->AddCommand("coop_save", CmdSave, 0, CoopText::ForConsole("Crysis Coop: the host saves the co-op progress now"));
	gEnv->pConsole->AddCommand("coop_resend_savedone", CmdResendSaveDone, 0,
		"Crysis Coop: coop_resend_savedone <checkpoint> sends that checkpoint's SaveDone on in the level again (repairs a campaign saved before 2026-11-04)");
}

void CoopSave::OnLoadingStart(const char* levelName)
{
	// (a level load: the entities and their ids are of another world now; a
	// save's list of them, and which save the world was, do not hold any
	// more, the review)
	s_savedIds.clear();
	s_worldSave.clear();
	s_readyLevel.clear();
	s_pending = false;
	s_levelStartSaved = false;
	s_quietUntil = -1.0f;
	s_quieted.clear();
	s_resendSaveDone.clear();
	// coop_continue: some other level than the saved one (coop_host, a level
	// change): no load then
	if ((s_loadState == eLS_WaitMap || s_loadState == eLS_WaitLevel) && stricmp(ShortLevelName(levelName), s_load.level.c_str()))
	{
		CryLogAlways("[CoopSave] %s is not the saved level %s: continue cancelled", levelName, s_load.level.c_str());
		s_loadState = eLS_None;
	}
	else if (s_loadState == eLS_WaitMap)
		s_loadState = eLS_WaitLevel;
}

void CoopSave::OnLevelReady(const char* levelName)
{
	PatchDialogHealth();
	s_readyLevel = ShortLevelName(levelName);
	s_levelStartSaved = s_loadState == eLS_WaitLevel;
}

void CoopSave::OnEngineSave(const char* file)
{
	if (!IsCoopSaveName(file))
		return;
	s_lastEngineFile = UserPath(file);
	// the folder and profile prefix the downloaded savegames go to
	const char* name = CryStringUtils::stristr(s_lastEngineFile.c_str(), "coop_checkpoint_");
	if (name)
		s_engineSaveDir = s_lastEngineFile.substr(0, name - s_lastEngineFile.c_str());
}

bool CoopSave::MarkSaveDone(const char* file)
{
	// (testing: COOP_TEST_OLD_SAVEDONE=1 saves as before 2026-11-04, unmarked)
	return IsCoopSaveName(file) && !OldSaveDone();
}

void CoopSave::OnEngineLoad(ILoadGame* pLoadGame)
{
	int mark = 0;
	s_loadedSaveDone = pLoadGame && pLoadGame->GetMetadata("CoopSaveDone", mark) && mark != 0;
}

void CoopSave::RequestCheckpoint(const char* name)
{
	if (!gEnv->bServer || s_readyLevel.empty() || s_loadState != eLS_None)
		return;
	s_pending = true;
	s_pendingName = name && name[0] ? name : "checkpoint";
	s_pendingFor = 0.0f;
	s_retryTimer = 0.0f;
	s_dialogFreeSeen = false;
	CryLogAlways("[CoopSave] checkpoint %s reached", s_pendingName.c_str());
	// the place the team goes back to when everybody is down; at a story
	// checkpoint the downed come back (the rules decide, see CoopOnCheckpoint)
	CoopRevive::OnCheckpoint(s_pendingName.c_str());
}

void CoopSave::FreeSavedIdSlot(SEntitySpawnParams& params)
{
	if (!EntitySystemKnown())
		return;
	IEntitySystem* pES = gEnv->pEntitySystem;
	if (params.id)
	{
		// a thing of the save with its own id: what holds its slot goes
		if (IEntity* pOther = SlotHolder(pES, params.id))
		{
			if (s_protected.count(pOther->GetId()))
			{
				CryLogAlways("[CoopSave] the load spawns %s (%s) with its saved id %u: %s, a player or what one carries, holds its slot and stays",
					params.sName ? params.sName : "", params.pClass->GetName(), params.id, pOther->GetName());
				return;
			}
			const EntityId other = pOther->GetId();
			const string what = string().Format("%s (%s, id %u)", pOther->GetName(), pOther->GetClass()->GetName(), other);
			CryLogAlways("[CoopSave] the load spawns %s (%s) with its saved id %u: %s held its slot%s", params.sName ? params.sName : "",
				params.pClass->GetName(), params.id, what.c_str(), RemoveNow(pES, pOther) ? ", removed" : ", could not be removed");
		}
		return;
	}
	// a broken piece made again with the id it had, whose slot belongs to a
	// thing of the save now: it gets a new id
	const EntityId forced = *(const EntityId*)((const char*)pES + FORCED_ID_OFFSET);
	if (!forced)
		return;
	std::map<unsigned, EntityId>::const_iterator kept = s_saveIdBySlot.find(forced & 0xFFFF);
	IEntity* pOther = SlotHolder(pES, forced);
	if ((kept == s_saveIdBySlot.end() || kept->second == forced) && !pOther)
		return;
	// the save's own piece made again with its own id, its slot held by
	// something the save does not have (a piece the last fight broke off): that
	// goes and the piece keeps its id. Given a new id it was made a second
	// time by the load right after: two palm trunks over the user's hut, one
	// where it breaks off (2026-10-15)
	if (kept != s_saveIdBySlot.end() && kept->second == forced && pOther && !s_protected.count(pOther->GetId()))
	{
		const string what = string().Format("%s (%s, id %u)", pOther->GetName(), pOther->GetClass()->GetName(), pOther->GetId());
		if (RemoveNow(pES, pOther))
		{
			CryLogAlways("[CoopSave] the load makes %s (%s) again with its saved id %u: %s held its slot, removed", params.sName ? params.sName : "",
				params.pClass->GetName(), forced, what.c_str());
			return;
		}
	}
	// (in a slot the save has no entity in: one the load frees and fills
	// again later would be taken)
	const EntityId newId = FreeIdOutsideSave(pES);
	CryLogAlways("[CoopSave] the load makes %s (%s) again with the id %u it had: that slot is %s now, the piece gets the id %u",
		params.sName ? params.sName : "", params.pClass->GetName(), forced, pOther ? pOther->GetName() : "kept for a thing of the save", newId);
	pES->SetNextSpawnId(newId);
}

bool CoopSave::IsLoadingSave()
{
	return s_loadState == eLS_Loading && s_loadIds;
}

bool CoopSave::IsLoadPending()
{
	return s_loadState != eLS_None;
}

bool CoopSave::IsCoopSaveName(const char* name)
{
	return name && CryStringUtils::stristr(name, "coop_checkpoint_") != 0;
}

namespace
{
	// After a load the world is rebuilt at once: debris of a broken house the
	// save had several times over, lying inside each other, was pushed apart
	// in the first frames, the furniture and the walls flew, a foundation slab
	// went up into the sky and the player in the hut was killed (the user's
	// campaign, 2026-10-15). For 10 s after a load no heavy loose thing near
	// a player (a rigid body of 10 kg or more: debris, props; no vehicles, no
	// people, no grenades) goes faster than 20 m/s; each one that tried is
	// told in the log once ([CoopBug])

	// After a load into the running level a physical thing can outlive the
	// entity it belongs to: its foreign data still points at the deleted
	// CEntity (pieces of the damaged hut, made with the wrong ids). The next
	// physics event of it that CryAction handles (OnPostStepLogged /
	// OnStateChangeLogged: GetEntityFromPhysics, then GetProxy) calls into the
	// freed memory; once that memory held a box geometry the host crashed in
	// CryPhysics.dll+0x10EB29 (CBoxGeom::PreparePolygon, read 0x2F), 1 load in
	// about 12 in the autotester's load-stress of 2026-10-16, with or without
	// the mod's own removals. Every frame while the world settles: a physical
	// thing whose entity is gone loses that pointer (CryAction then finds no
	// entity for its events and skips them)
	int s_danglingCleared = 0;
	void ClearDanglingPhysicsImpl(bool everything)
	{
		IEntitySystem* pES = gEnv->pEntitySystem;
		IPhysicalWorld* pWorld = gEnv->pPhysicalWorld;
		if (!pES || !pWorld)
			return;
		std::set<const void*> live;
		IEntityItPtr pIt = pES->GetEntityIterator();
		pIt->MoveFirst();
		while (IEntity* pEntity = pIt->Next())
			live.insert(pEntity);
		// (into a list of its own: the world's list is shared, and while the
		// 12000 things of the level were looked at it was filled anew, the
		// host crashed on a pointer from it, 2026-10-16; only things that move,
		// the deleted entities' left-overs were always rigid bodies)
		static std::vector<IPhysicalEntity*> s_list(8192);
		IPhysicalEntity** ppList = &s_list[0];
		const Vec3 big(1e5f, 1e5f, 1e5f);
		// (everything: living things and ropes too, never the static ones: a
		// query of them makes the level's on-demand placeholders physical)
		const int types = ent_sleeping_rigid | ent_rigid | (everything ? ent_living | ent_independent : 0);
		int n = pWorld->GetEntitiesInBox(-big, big, ppList, types, (int)s_list.size());
		if (n > (int)s_list.size())
		{
			s_list.resize(n + 1024);
			ppList = &s_list[0];
			n = pWorld->GetEntitiesInBox(-big, big, ppList, types, (int)s_list.size());
		}
		if (ppList != &s_list[0])
			return;    // (not filled into ours: not safe to walk)
		n = min(n, (int)s_list.size());
		for (int i = 0; i < n; ++i)
		{
			IPhysicalEntity* pPhys = ppList[i];
			if (!pPhys)
				continue;
			pe_params_foreign_data fd;
			if (!pPhys->GetParams(&fd) || fd.iForeignData != PHYS_FOREIGN_ID_ENTITY || !fd.pForeignData || live.count(fd.pForeignData))
				continue;
			pe_params_foreign_data clear;
			clear.pForeignData = 0;
			clear.iForeignData = -1;
			pPhys->SetParams(&clear, 1);    // (at once: a queued change would come after the next event)
			if (++s_danglingCleared <= 20)
			{
				char what[256];
				CoopAI::DescribePhysical(pPhys, what, sizeof(what));
				CryLogAlways("[CoopSave] after the load a physical thing (type %d) still belonged to a deleted entity: let go of it (%s)", pPhys->GetType(), what);
			}
		}
	}

	void Settle()
	{
		if (s_settleUntil < 0.0f)
			return;
		if (s_shieldUntil >= 0.0f && gEnv->pTimer->GetAsyncCurTime() > s_shieldUntil)
		{
			s_shieldUntil = -1.0f;
			if (ICVar* pShield = gEnv->pConsole->GetCVar("coop_load_shield"))
				pShield->Set(0);
		}
		const float now = gEnv->pTimer->GetAsyncCurTime();
		if (now > s_settleUntil)
		{
			if (s_settleSlowed > 0)
				CryLogAlways("[CoopSave] the 10 s after the load are over: %d things were slowed down", s_settleSlowed);
			if (s_danglingCleared > 0)
				CryLogAlways("[CoopSave] the 10 s after the load are over: %d physical things of deleted entities let go of", s_danglingCleared);
			s_danglingCleared = 0;
			s_settleUntil = -1.0f;
			s_settleTold.clear();
			s_settleSlowed = 0;
			return;
		}
		if (now < s_settleAt)
			return;
		s_settleAt = now + 0.05f;
		const float MAX_SPEED = 20.0f, MIN_MASS = 10.0f, RADIUS = 80.0f;
		IActorIteratorPtr pActors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		std::set<IPhysicalEntity*> seen;
		while (IActor* pPlayer = pActors->Next())
		{
			if (!pPlayer->IsPlayer())
				continue;
			const Vec3 at = pPlayer->GetEntity()->GetWorldPos();
			// (into a list of its own, as ClearDanglingPhysics)
			static std::vector<IPhysicalEntity*> s_box(4096);
			IPhysicalEntity** ppList = &s_box[0];
			int n = gEnv->pPhysicalWorld->GetEntitiesInBox(at - Vec3(RADIUS), at + Vec3(RADIUS), ppList, ent_rigid | ent_sleeping_rigid, (int)s_box.size());
			if (ppList != &s_box[0])
				continue;
			n = min(n, (int)s_box.size());
			for (int i = 0; i < n; ++i)
			{
				IPhysicalEntity* pPhys = ppList[i];
				if (!pPhys || pPhys->GetType() != PE_RIGID || !seen.insert(pPhys).second)
					continue;
				pe_status_dynamics dyn;
				if (!pPhys->GetStatus(&dyn) || dyn.mass < MIN_MASS)
					continue;
				const float speed = dyn.v.GetLength();
				if (speed <= MAX_SPEED)
					continue;
				// no vehicles: a helicopter, a VTOL, a boat or a hovercraft is a
				// rigid body too (only wheeled ones are not), and flies or sails
				// faster than this (the review, 2026-10-15)
				IEntity* pEntity = gEnv->pEntitySystem->GetEntityFromPhysics(pPhys);
				if (pEntity && g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(pEntity->GetId()))
					continue;
				pe_action_set_velocity v;
				v.v = dyn.v * (MAX_SPEED / speed);
				v.w = dyn.w.GetLength() > 6.0f ? dyn.w * (6.0f / dyn.w.GetLength()) : dyn.w;
				pPhys->Action(&v);
				++s_settleSlowed;
				const EntityId id = pEntity ? pEntity->GetId() : 0;
				if (s_settleTold.insert(id).second && s_settleTold.size() <= 20)
				{
					const Vec3 p = pEntity ? pEntity->GetWorldPos() : dyn.centerOfMass;
					CryLogAlways("[CoopBug] after the load %s (%s, %u, %.0f kg) flew at %.0f m/s at %.0f %.0f %.0f: slowed to %.0f (%.1f s after the load)",
						pEntity ? pEntity->GetName() : "a physical thing", pEntity ? pEntity->GetClass()->GetName() : "-", id, dyn.mass, speed,
						p.x, p.y, p.z, MAX_SPEED, now - (s_settleUntil - 10.0f));
				}
			}
		}
	}
}

void CoopSave::ClearDanglingPhysics(bool everything)
{
	if (gEnv->bServer)
		ClearDanglingPhysicsImpl(everything);
}

void CoopSave::AfterFrameworkUpdate()
{
	// (entities are deleted in the framework's update, and the physics
	// events of the next frame come before this module's update: checked
	// here too)
	// (the first 3 frames after the load, then once a second: a sweep of the
	// level's moving things costs a few ms)
	if (gEnv->bServer && s_settleUntil >= 0.0f)
	{
		const float now = gEnv->pTimer->GetAsyncCurTime();
		if (s_sweepFrames < 3 || now >= s_sweepAt)
		{
			++s_sweepFrames;
			s_sweepAt = now + 1.0f;
			ClearDanglingPhysicsImpl(false);
		}
	}
}

void CoopSave::Update(float frameTime)
{
	if (!g_pGame)
		return;
	UpdateContinue();
	if (gEnv->bServer && !s_resendSaveDone.empty() && s_loadState == eLS_None && gEnv->pTimer->GetAsyncTime() >= s_resendSaveDoneAt)
	{
		// (one at a time, 3 s apart: their dialogs wait for each other through
		// the level's own dialog token then, not started in the same moment)
		const string name = s_resendSaveDone.front();
		s_resendSaveDone.erase(s_resendSaveDone.begin());
		s_resendSaveDoneAt = gEnv->pTimer->GetAsyncTime() + CTimeValue(3.0f);
		const int sent = CoopFlowResendSaveDone(name.c_str());
		if (sent)
			CryLogAlways("[CoopSave] checkpoint %s was saved before its SaveDone reached the level (the mod before 2026-11-04): sent on now (%d)", name.c_str(), sent);
		else
			CryLogAlways("[CoopSave] checkpoint %s: no checkpoint node of that name goes on from SaveDone here", name.c_str());
	}
	if (s_pending && !CoopAI::DialogBusy())
		s_dialogFreeSeen = true;
	if (gEnv->bServer && gEnv->pPhysicalWorld)
		Settle();
	if (gEnv->bServer && s_noMoveCheckUntil >= 0.0f)
	{
		if (gEnv->pTimer->GetAsyncCurTime() > s_noMoveCheckUntil)
			s_noMoveCheckUntil = -1.0f;
		else
			ResyncNoMove("after the load");
	}
	if (gEnv->bServer && s_colliderCheckUntil >= 0.0f)
	{
		if (gEnv->pTimer->GetAsyncCurTime() > s_colliderCheckUntil)
			s_colliderCheckUntil = -1.0f;
		else
			ResyncCollider();
	}
	if (!gEnv->bServer || s_readyLevel.empty())
		return;
	IGameFramework* pFramework = g_pGame->GetIGameFramework();

	if (s_loadState == eLS_WaitLevel)
	{
		// once the host plays the level (his player spawned)
		s_loadWait += frameTime;
		IActor* pHost = pFramework->GetClientActor();
		// in place: a moment for the relay to tell the friends (the host may
		// be down: everybody is)
		if (s_loadInPlace ? (s_loadWait > 1.5f && pFramework->IsGameStarted())
			: (pFramework->IsGameStarted() && pHost && pHost->GetHealth() > 0 && s_loadWait > 1.0f))
		{
			s_loadKeepClients = s_loadInPlace;
			s_loadInPlace = false;
			LoadNow();
			s_loadKeepClients = false;
		}
		else if (s_loadWait > LOAD_TIMEOUT)
		{
			CryLogAlways("[CoopSave] the level did not get ready: the saved game is not loaded");
			s_loadState = eLS_None;
		}
		return;
	}

	if (!s_pCheckpoints || !s_pCheckpoints->GetIVal())
		return;
	if (!s_levelStartSaved && pFramework->IsGameStarted())
	{
		s_levelStartSaved = true;
		if (!s_pending)
			RequestCheckpoint((s_readyLevel + "_start").c_str());
	}
	if (!s_pending)
		return;
	s_pendingFor += frameTime;
	s_retryTimer -= frameTime;
	if (s_retryTimer > 0.0f)
		return;
	s_retryTimer = 1.0f;
	if (const char* why = CannotSave())
	{
		if (s_pendingFor > 300.0f)
		{
			CryLogAlways("[CoopSave] checkpoint %s dropped (%s for 5 minutes)", s_pendingName.c_str(), why);
			s_pending = false;
		}
		return;
	}
	// first the soldiers forget the other players (see QuietRemotePlayers)
	if (s_quietUntil < 0.0f)
	{
		if (QuietRemotePlayers())
		{
			s_quietUntil = gEnv->pTimer->GetCurrTime() + 0.6f;
			s_retryTimer = 0.0f;
			return;
		}
	}
	else if (gEnv->pTimer->GetCurrTime() < s_quietUntil)
	{
		s_retryTimer = 0.0f;
		return;
	}
	s_quietUntil = -1.0f;
	s_pending = false;
	SaveCheckpoint(s_pendingName);
	UnquietRemotePlayers();
}

// ---------------------------------------------------------------------------
// the co-op menu (CoopMenu) and the console commands share these

void CoopSave::RequestCampaigns()
{
	if (s_contState == eCS_None)
		StartListing(true, false, "", false, true);
}

bool CoopSave::CampaignsReady(std::vector<SCampaignInfo>& out)
{
	if (!s_menuListReady || s_contState == eCS_Listing)
		return false;
	out.clear();
	for (size_t i = 0; i < s_contList.size(); ++i)
	{
		const SEntry& e = s_contList[i];
		SCampaignInfo c;
		c.id = e.campaign;
		c.name = e.name;
		c.level = e.level;
		c.checkpoint = e.checkpoint;
		c.host = e.host;
		c.stamp = e.Stamp();
		c.local = e.localStamp != 0;
		c.cloud = e.cloudStamp != 0;
		c.cloudNewer = e.cloudStamp > e.localStamp;
		c.own = !e.cloudStamp || e.cloudOwn;
		out.push_back(c);
	}
	return true;
}

bool CoopSave::IsBusy()
{
	return s_contState != eCS_None || s_loadState != eLS_None;
}

const char* CoopSave::MenuStatus()
{
	return s_menuStatus.c_str();
}

int CoopSave::LevelCount()
{
	return (int)(sizeof(LEVELS) / sizeof(LEVELS[0]));
}

const char* CoopSave::LevelName(int index)
{
	return index >= 0 && index < LevelCount() ? LEVELS[index] : "";
}

const char* CoopSave::LevelTitle(const char* level)
{
	static const char* titles[] = { "Contact", "Recovery", "Relic", "Assault", "Onslaught", "Awakening", "Core",
		"Paradise Lost", "Exodus", "Ascension", "Reckoning" };
	for (int i = 0; i < LevelCount(); ++i)
		if (level && !stricmp(level, LEVELS[i]))
			return titles[i];
	return level ? level : "";
}

void CoopSave::NewCampaign(const char* level, const char* name)
{
	HostNew(level && level[0] ? level : LEVELS[0], name ? name : "");
}

void CoopSave::ContinueCampaign(const char* id, bool previous)
{
	StartListing(false, false, id ? id : "", previous);
}

void CoopSave::DeleteCampaign(const char* id)
{
	if (id && id[0])
		StartListing(false, true, id, false);
}

void CoopSave::SaveNow()
{
	if (!gEnv->bServer || !CoopAI::IsCoopSession())
	{
		Status("Only the host of a co-op game can save");
		return;
	}
	RequestCheckpoint("manual");
	if (const char* why = CannotSave())
	{
		string text;
		text.Format("The game will be saved as soon as possible (%s)", why);
		Status(text.c_str());
	}
	else
		s_menuStatus = "Saving...";
}

void CoopSave::LoadCheckpoint(bool previous)
{
	if (!gEnv->bServer || s_campaign.empty())
	{
		Status("No campaign is being played here (Continue picks one)");
		return;
	}
	StartListing(false, false, s_campaign, previous);
}

bool CoopSave::HasCheckpoint()
{
	SProgress p;
	return gEnv->bServer && !s_campaign.empty() && ReadProgress(CampaignFile(s_campaign, "progress.txt"), p) && !p.save.empty();
}

namespace
{
	// is this key bound to that action (the "singleplayer" action map has
	// them; a network game turns that map off)
	bool KeyOf(const char* action, const char* key)
	{
		IActionMapManager* pAM = g_pGame->GetIGameFramework()->GetIActionMapManager();
		if (!pAM || !key || !key[0])
			return false;
		static const char* maps[] = { "singleplayer", "default" };
		for (int m = 0; m < 2; ++m)
		{
			IActionMap* pMap = pAM->GetActionMap(maps[m]);
			const char* keys[4] = { 0, 0, 0, 0 };
			SActionMapBindInfo info = { action, keys, 0 };
			if (!pMap || !pMap->GetBindInfo(ActionId(action), info, 4))
				continue;
			for (int i = 0; i < info.nKeys && i < 4; ++i)
				if (keys[i] && !stricmp(keys[i], key))
					return true;
		}
		return false;
	}
}

bool CoopSave::OnGameKey(const SInputEvent& event)
{
	if (event.deviceId != eDI_Keyboard || event.state != eIS_Pressed || !CoopAI::IsCoopSession())
		return false;
	if (gEnv->pConsole->GetStatus() || !g_pGame->GetIGameFramework()->IsGameStarted())
		return false;
	const char* key = event.keyName.c_str();
	const bool save = KeyOf("save", key);
	const bool load = !save && (KeyOf("loadLastSave", key) || KeyOf("load", key));
	if (!save && !load)
		return false;
	if (!gEnv->bServer)
	{
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->OnTextMessage(eTextMessageError, "Only the host saves and loads the co-op game");
		return true;
	}
	if (save)
	{
		CryLogAlways("[CoopSave] quick save key (%s)", key);
		SaveNow();
		if (CGameRules* pRules = g_pGame->GetGameRules())
			pRules->OnTextMessage(eTextMessageInfo, s_menuStatus.empty() ? "Saving..." : s_menuStatus.c_str());
	}
	else if (HasCheckpoint())
	{
		CryLogAlways("[CoopSave] quick load key (%s): back to the last checkpoint", key);
		Notify("The host loads the last checkpoint");
		LoadCheckpoint(false);
	}
	else
		TellHost("There is no checkpoint of this campaign to load yet");
	return true;
}

const char* CoopSave::CurrentCampaign()
{
	return s_campaignName.c_str();
}

bool CoopSave::PreviousIsNewer(const char* id)
{
	// (the menu asks every frame: the files read every 2 s at most)
	static string s_id;
	static bool s_newer = false;
	const string campaign = id ? string(id) : s_campaign;
	const float now = gEnv->pTimer->GetAsyncCurTime();
	if (campaign != s_id || now - s_prevNewerAt > 2.0f)
	{
		s_id = campaign;
		s_prevNewerAt = now;
		SProgress cur, prev;
		// ("2026-10-21 19:23:56": compared as text)
		s_newer = !campaign.empty() && ReadProgress(CampaignFile(campaign, "progress.txt"), cur)
			&& ReadProgress(CampaignFile(campaign, "progress_prev.txt"), prev) && strcmp(prev.time.c_str(), cur.time.c_str()) > 0;
	}
	return s_newer;
}
