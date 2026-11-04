/*************************************************************************
  Crytek Source File.
  Copyright (C), Crytek Studios, 2001-2006.
 -------------------------------------------------------------------------
  $Id$
  $DateTime$
  
 -------------------------------------------------------------------------
  History:
  - 14:02:2006   11:29 : Created by AlexL
	- 04:04:2006	 17:30 : Extended by Jan Muller

*************************************************************************/
#include "StdAfx.h"
#include "CoopAI.h"
#include "CoopSave.h"
#include "CoopRevive.h"
#include "ScriptBind_HUD.h"
#include "HUD.h"
#include "IGameObject.h"
#include "Game.h"
#include "GameRules.h"
#include "HUDRadar.h"
#include "HUD/HUDPowerStruggle.h"
#include "HUD/HUDCrosshair.h"
#include "Menus/FlashMenuObject.h"

//------------------------------------------------------------------------
CScriptBind_HUD::CScriptBind_HUD(ISystem *pSystem, IGameFramework *pGameFramework)
: m_pSystem(pSystem),
	m_pSS(pSystem->GetIScriptSystem()),
	m_pGameFW(pGameFramework)
{
	Init(m_pSS, m_pSystem);
	SetGlobalName("HUD");

	RegisterMethods();
	RegisterGlobals();
}

//------------------------------------------------------------------------
CScriptBind_HUD::~CScriptBind_HUD()
{
}

//------------------------------------------------------------------------
void CScriptBind_HUD::RegisterGlobals()
{
	m_pSS->SetGlobalValue("MO_DEACTIVATED", CHUDMissionObjective::DEACTIVATED);
	m_pSS->SetGlobalValue("MO_COMPLETED", CHUDMissionObjective::COMPLETED);
	m_pSS->SetGlobalValue("MO_FAILED", CHUDMissionObjective::FAILED);
	m_pSS->SetGlobalValue("MO_ACTIVATED", CHUDMissionObjective::ACTIVATED);

	m_pSS->SetGlobalValue("eBLE_Information", eBLE_Information);
	m_pSS->SetGlobalValue("eBLE_Currency", eBLE_Currency);
	m_pSS->SetGlobalValue("eBLE_Warning", eBLE_Warning);
	m_pSS->SetGlobalValue("eBLE_System", eBLE_System);
}

//------------------------------------------------------------------------
void CScriptBind_HUD::RegisterMethods()
{
#undef SCRIPT_REG_CLASSNAME
#define SCRIPT_REG_CLASSNAME &CScriptBind_HUD::

	SCRIPT_REG_TEMPLFUNC(SetObjectiveStatus,"objective,status,silent");
	SCRIPT_REG_TEMPLFUNC(GetObjectiveStatus,"");
	SCRIPT_REG_TEMPLFUNC(SetMainObjective, "objective");
	SCRIPT_REG_FUNC(GetMainObjective);
	SCRIPT_REG_TEMPLFUNC(SetObjectiveEntity,"objective,entity");
	SCRIPT_REG_TEMPLFUNC(DrawStatusText, "text");
	SCRIPT_REG_TEMPLFUNC(SetUsability, "objId, message");
	SCRIPT_REG_TEMPLFUNC(CoopIsVehicleCrewHostile, "vehicleId, userId");
	SCRIPT_REG_TEMPLFUNC(CoopIsAirborne, "playerId");
	SCRIPT_REG_FUNC(CoopIsPlayingCutscene);
	SCRIPT_REG_FUNC(CoopLoadCheckpoint);
	SCRIPT_REG_TEMPLFUNC(CoopReviveState, "op, targetId, reviverId, seconds");
	SCRIPT_REG_FUNC(ReloadLevel);
	SCRIPT_REG_FUNC(ReloadLevelSavegame);
	SCRIPT_REG_FUNC(TacWarning);
	SCRIPT_REG_FUNC(HitIndicator);
	SCRIPT_REG_TEMPLFUNC(DamageIndicator, "weaponId, shooterId, direction, onVehicle");
	SCRIPT_REG_TEMPLFUNC(EnteredBuyZone, "zoneId, entered");
	SCRIPT_REG_TEMPLFUNC(EnteredServiceZone, "zoneId, entered");
	SCRIPT_REG_TEMPLFUNC(UpdateBuyList, "");
	SCRIPT_REG_TEMPLFUNC(RadarShowVehicleReady, "vehicleId");
	SCRIPT_REG_TEMPLFUNC(AddEntityToRadar, "entityId");
	SCRIPT_REG_TEMPLFUNC(RemoveEntityFromRadar, "entityId");
	SCRIPT_REG_TEMPLFUNC(ShowKillZoneTime, "active, seconds");
	SCRIPT_REG_TEMPLFUNC(OnPlayerVehicleBuilt, "vehicleId, playerId");
	SCRIPT_REG_FUNC(StartPlayerFallAndPlay);
	SCRIPT_REG_TEMPLFUNC(ShowDeathFX, "type");
	SCRIPT_REG_TEMPLFUNC(BattleLogEvent, "type, msg, [p1], [p2], [p3], [p4]");
	SCRIPT_REG_TEMPLFUNC(OnItemBought, "success, itemName");
	SCRIPT_REG_FUNC(FakeDeath);
	SCRIPT_REG_TEMPLFUNC(ShowWarningMessage, "warning, text");
	SCRIPT_REG_TEMPLFUNC(GetMapGridCoord, "x, y");
	SCRIPT_REG_TEMPLFUNC(OpenPDA, "show, buymenu");

	SCRIPT_REG_TEMPLFUNC(ShowCaptureProgress, "show");
	SCRIPT_REG_TEMPLFUNC(SetCaptureProgress, "progress");
	SCRIPT_REG_TEMPLFUNC(SetCaptureContested, "contested");
	SCRIPT_REG_TEMPLFUNC(ShowConstructionProgress, "show, queued, constructionTime");
	SCRIPT_REG_TEMPLFUNC(ShowReviveCycle, "show");
	SCRIPT_REG_TEMPLFUNC(SpawnGroupInvalid, "");
	
	SCRIPT_REG_TEMPLFUNC(SetProgressBar, "show, percent, text");
	SCRIPT_REG_TEMPLFUNC(DisplayBigOverlayFlashMessage, "msg, duration, posX, posY, color");
	SCRIPT_REG_TEMPLFUNC(FadeOutBigOverlayFlashMessage, "");
	SCRIPT_REG_TEMPLFUNC(GetLastInGameSave, "");
	
#undef SCRIPT_REG_CLASSNAME
}

//------------------------------------------------------------------------
int CScriptBind_HUD::SetObjectiveStatus(IFunctionHandler *pH,const char* pObjectiveID, int status, bool silent)
{
	CoopAI::TraceScriptCall("HUD.SetObjectiveStatus", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (!pHUD)
		return pH->EndFunction();
	CHUDMissionObjective* pObj = pHUD->GetMissionObjectiveSystem().GetMissionObjective(pObjectiveID);
	if (pObj)
	{
		pObj->SetSilent(silent);
		pObj->SetStatus((CHUDMissionObjective::HUDMissionStatus)status);
	}
	else
		GameWarning("CScriptBind_HUD::Tried to access non existing MissionObjective '%s'", pObjectiveID);
	return pH->EndFunction();  
}

//------------------------------------------------------------------------
int CScriptBind_HUD::GetObjectiveStatus(IFunctionHandler* pH, const char* pObjectiveID)
{	
	CHUD *pHUD = g_pGame->GetHUD();
	if (!pHUD)
		return pH->EndFunction();
	CHUDMissionObjective* pObj = pHUD->GetMissionObjectiveSystem().GetMissionObjective(pObjectiveID);
	if (pObj)
	{
		return pH->EndFunction(pObj->GetStatus());
	}
	else
		GameWarning("CScriptBind_HUD::Tried to access non existing MissionObjective '%s'", pObjectiveID);

	return pH->EndFunction(); 
}

//------------------------------------------------------------------------
int CScriptBind_HUD::SetMainObjective(IFunctionHandler* pH, const char* pObjectiveID)
{
	CHUD *pHUD = g_pGame->GetHUD();
	if (!pHUD || !pObjectiveID)
		return pH->EndFunction();
	pHUD->SetMainObjective(pObjectiveID, true);

	return pH->EndFunction();
}

//------------------------------------------------------------------------
int CScriptBind_HUD::GetMainObjective(IFunctionHandler* pH)
{
	CHUD* pHUD = g_pGame->GetHUD();
	if(!pHUD)
		return pH->EndFunction();

	return pH->EndFunction(pHUD->GetMainObjective());
}

//------------------------------------------------------------------------
int CScriptBind_HUD::SetObjectiveEntity(IFunctionHandler *pH,const char* pObjectiveID, ScriptHandle entityID)
{
	CoopAI::TraceScriptCall("HUD.SetObjectiveEntity", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (!pHUD)
		return pH->EndFunction();
	CHUDMissionObjective* pObj = pHUD->GetMissionObjectiveSystem().GetMissionObjective(pObjectiveID);
	if (pObj)
		pObj->SetTrackedEntity((EntityId)entityID.n);
	else
		GameWarning("CScriptBind_HUD::Tried to access non existing MissionObjective '%s'", pObjectiveID);
	return pH->EndFunction();  
}

// Crysis Coop: "enemies of his inside?" for a vehicle he would use (the
// vehicle's own check let the host in with an enemy driver; a client has no
// AI objects at all)
int CScriptBind_HUD::CoopIsVehicleCrewHostile(IFunctionHandler *pH, ScriptHandle vehicleId, ScriptHandle userId)
{
	IVehicle* pVehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle((EntityId)vehicleId.n);
	return pH->EndFunction(CoopAI::IsVehicleCrewHostile(pVehicle, (EntityId)userId.n));
}

int CScriptBind_HUD::CoopIsAirborne(IFunctionHandler *pH, ScriptHandle playerId)
{
	return pH->EndFunction(CoopAI::IsAirborne((EntityId)playerId.n));
}

// the revive state from the rules (see CoopRevive::OnState)
int CScriptBind_HUD::CoopReviveState(IFunctionHandler *pH, int op, ScriptHandle targetId, ScriptHandle reviverId, float seconds)
{
	CoopRevive::OnState(op, (EntityId)targetId.n, (EntityId)reviverId.n, seconds, true);
	return pH->EndFunction();
}

// Crysis Coop (server): the whole team is down: the campaign's last
// checkpoint is loaded, as in single player; false: there is none
int CScriptBind_HUD::CoopLoadCheckpoint(IFunctionHandler *pH)
{
	if (!CoopSave::HasCheckpoint())
		return pH->EndFunction(false);
	CoopSave::LoadCheckpoint(false);
	return pH->EndFunction(true);
}

int CScriptBind_HUD::CoopIsPlayingCutscene(IFunctionHandler *pH)
{
	IViewSystem* pView = g_pGame->GetIGameFramework()->GetIViewSystem();
	return pH->EndFunction(pView && pView->IsPlayingCutScene());
}

int CScriptBind_HUD::SetUsability(IFunctionHandler *pH, int objId, const char *message)
{
	CoopAI::TraceScriptCall("HUD.SetUsability", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (!pHUD)
		return pH->EndFunction();

	int usable = (gEnv->pEntitySystem->GetEntity(objId))?1:0;
	string textLabel;
	bool gotMessage = (message && strlen(message) != 0);
	if(gotMessage)
		textLabel = message;
	string param;
	if(usable == 1)
	{
		if(IVehicle *pVehicle = gEnv->pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(objId))
		{
			textLabel = "@use_vehicle";
			if(IActor *pActor = g_pGame->GetIGameFramework()->GetClientActor())
			{
				int pteamId=g_pGame->GetGameRules()->GetTeam(pActor->GetEntityId());
				int vteamId=g_pGame->GetGameRules()->GetTeam(objId);
			
				if (vteamId && vteamId!=pteamId)
				{
					usable = 2;
					textLabel = "@use_vehicle_locked";
				}
			}
		}
		else if(IItem *pItem = gEnv->pGame->GetIGameFramework()->GetIItemSystem()->GetItem(objId))
		{
			CActor *pActor = (CActor*)(gEnv->pGame->GetIGameFramework()->GetClientActor());
			if(pActor)
			{
				if(!gotMessage)
					return pH->EndFunction(); 
				//Offhand controls pick up messages
				/*if(!pActor->CheckInventoryRestrictions(pItem->GetEntity()->GetClass()->GetName()))
				{
					usable = 2;
					textLabel = "@inventory_full";
				}
				else
				{
					if(!gotMessage)
						return pH->EndFunction();  
				}*/
			}
		}
		else
		{
			// Crysis Coop: level objects without a message of their own (the
			// campaign's consoles, switches...) get the generic "use" prompt
			// as in single player
			if(gEnv->bMultiplayer && !gotMessage && !CoopAI::IsCoopSession())
				usable = 0; 
			else if(!gotMessage)
				textLabel = "@pick_object";
		}
	}
	else
		textLabel = ""; //turn off text

	pHUD->GetCrosshair()->SetUsability(usable, textLabel.c_str(), (param.empty())?NULL:param.c_str());
	return pH->EndFunction();  
}

int CScriptBind_HUD::DrawStatusText(IFunctionHandler *pH, const char* pText)
{
	CoopAI::TraceScriptCall("HUD.DrawStatusText", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (!pHUD)
		return pH->EndFunction();

	pHUD->TextMessage(pText);

	return pH->EndFunction(); 
}

//-------------------------------------------------------------------------------------------------
int CScriptBind_HUD::ReloadLevel(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.ReloadLevel", pH);
	string command("map ");
	command.append(gEnv->pGame->GetIGameFramework()->GetLevelName());
	gEnv->pConsole->ExecuteString(command.c_str());
	return pH->EndFunction();
}

int CScriptBind_HUD::ReloadLevelSavegame(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.ReloadLevelSavegame", pH);
	gEnv->pGame->InitMapReloading();
	return pH->EndFunction();
}

int CScriptBind_HUD::TacWarning(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.TacWarning", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (!pHUD)
		return pH->EndFunction();
	std::vector<CHUDRadar::RadarEntity> buildings = *(pHUD->GetRadar()->GetBuildings());
	for(int i = 0; i < buildings.size(); ++i)
	{
		IEntity *pEntity = gEnv->pEntitySystem->GetEntity(buildings[i].m_id);
		if(!stricmp(pEntity->GetClass()->GetName(), "HQ"))
		{
			Vec3 pos = pEntity->GetWorldPos();
			pos.z += 10;
			ISound *pSound = gEnv->pSoundSystem->CreateSound("sounds/interface:multiplayer_interface:mp_tac_alarm_ambience", FLAG_SOUND_3D);
			if(pSound)
			{
				pSound->SetPosition(pos);
				pSound->Play();
			}
		}
	}
	return pH->EndFunction();
}

int CScriptBind_HUD::EnteredBuyZone(IFunctionHandler *pH, ScriptHandle zoneId, bool entered)
{
	CoopAI::TraceScriptCall("HUD.EnteredBuyZone", pH);
	// call the hud, tell him we entered a buy zone
	// the hud itself needs to keep track of which team owns the zone and enable/disable buying accordingly
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->GetPowerStruggleHUD()->UpdateBuyZone(entered, (EntityId)zoneId.n);

	return pH->EndFunction();
}

int CScriptBind_HUD::EnteredServiceZone(IFunctionHandler *pH, ScriptHandle zoneId, bool entered)
{
	CoopAI::TraceScriptCall("HUD.EnteredServiceZone", pH);
	// call the hud, tell him we entered a service zone
	// the hud itself needs to keep track of which team owns the zone and enable/disable buying accordingly
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->GetPowerStruggleHUD()->UpdateServiceZone(entered, (EntityId)zoneId.n);

	return pH->EndFunction();
}

int CScriptBind_HUD::UpdateBuyList(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.UpdateBuyList", pH);
	// something that might have changed item availability happened, so we better update our list
	CHUD *pHUD = g_pGame->GetHUD();

	if (pHUD && pHUD->GetPowerStruggleHUD())
	{
		pHUD->GetPowerStruggleHUD()->UpdateBuyList();
		pHUD->GetPowerStruggleHUD()->UpdateBuyZone(true, 0);
		pHUD->GetPowerStruggleHUD()->UpdateServiceZone(true, 0);
	}

	return pH->EndFunction();
}


int CScriptBind_HUD::DamageIndicator(IFunctionHandler *pH, ScriptHandle weaponId, ScriptHandle shooterId, Vec3 direction, bool onVehicle)
{
	CoopAI::TraceScriptCall("HUD.DamageIndicator", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
	{
		pHUD->IndicateDamage((EntityId)weaponId.n, direction, onVehicle);
		pHUD->ShowTargettingAI((EntityId)shooterId.n);
	}
	return pH->EndFunction();
}

int CScriptBind_HUD::HitIndicator(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.HitIndicator", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->IndicateHit();
	return pH->EndFunction();
}

int CScriptBind_HUD::RadarShowVehicleReady(IFunctionHandler *pH, ScriptHandle vehicleId)
{
	CoopAI::TraceScriptCall("HUD.RadarShowVehicleReady", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->GetRadar()->ShowEntityTemporarily(EWayPoint, (EntityId)vehicleId.n);

	return pH->EndFunction();
}

int CScriptBind_HUD::AddEntityToRadar(IFunctionHandler *pH, ScriptHandle entityId)
{
	CoopAI::TraceScriptCall("HUD.AddEntityToRadar", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->GetRadar()->AddEntityToRadar((EntityId)entityId.n);

	return pH->EndFunction();
}

int CScriptBind_HUD::RemoveEntityFromRadar(IFunctionHandler *pH, ScriptHandle entityId)
{
	CoopAI::TraceScriptCall("HUD.RemoveEntityFromRadar", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->GetRadar()->RemoveFromRadar((EntityId)entityId.n);

	return pH->EndFunction();
}

int CScriptBind_HUD::ShowKillZoneTime(IFunctionHandler *pH, bool active, int seconds)
{
	CoopAI::TraceScriptCall("HUD.ShowKillZoneTime", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->ShowKillAreaWarning(active, seconds);
	return pH->EndFunction();
}

int CScriptBind_HUD::StartPlayerFallAndPlay(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.StartPlayerFallAndPlay", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->StartPlayerFallAndPlay();
	return pH->EndFunction();
}

int CScriptBind_HUD::OnPlayerVehicleBuilt(IFunctionHandler *pH, ScriptHandle playerId, ScriptHandle vehicleId)
{
	CoopAI::TraceScriptCall("HUD.OnPlayerVehicleBuilt", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->OnPlayerVehicleBuilt((EntityId)playerId.n, (EntityId)vehicleId.n);
	return pH->EndFunction();
}

int CScriptBind_HUD::ShowDeathFX(IFunctionHandler *pH, int type)
{
	CoopAI::TraceScriptCall("HUD.ShowDeathFX", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD)
		pHUD->ShowDeathFX(type);
	return pH->EndFunction();
}

int CScriptBind_HUD::OnItemBought(IFunctionHandler *pH, bool success, const char* itemName)
{
	CoopAI::TraceScriptCall("HUD.OnItemBought", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD)
		pHUD->PlaySound(success?ESound_BuyBeep:ESound_BuyError);

	if(success && itemName && pHUD->GetPowerStruggleHUD())
	{
		pHUD->GetPowerStruggleHUD()->SetLastPurchase(itemName);
	}

	return pH->EndFunction();
}

int CScriptBind_HUD::BattleLogEvent(IFunctionHandler *pH, int type, const char *msg)
{
	CoopAI::TraceScriptCall("HUD.BattleLogEvent", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD)
	{
		string p[4];
		for (int i=0;i<pH->GetParamCount()-2;i++)
		{
			switch(pH->GetParamType(3+i))
			{
			case svtPointer:
				{
					ScriptHandle sh;
					pH->GetParam(3+i, sh);

					if (IEntity *pEntity=gEnv->pEntitySystem->GetEntity((EntityId)sh.n))
						p[i]=pEntity->GetName();
				}
				break;
			default:
				{
					ScriptAnyValue value;
					pH->GetParamAny(3+i, value);
					switch(value.GetVarType())
					{
					case svtNumber:
						p[i].Format("%g", value.number);
						break;
					case svtString:
						p[i]=value.str;
						break;
					case svtBool:
						p[i]=value.b?"true":"false";
						break;
					default:
						break;
					}			
				}
				break;
			}
		}

		pHUD->BattleLogEvent(type, msg, p[0].c_str(), p[1].c_str(), p[2].c_str(), p[3].c_str());
	}

	return pH->EndFunction();
}

int CScriptBind_HUD::ShowWarningMessage(IFunctionHandler *pH, int message, const char* text)
{
	CoopAI::TraceScriptCall("HUD.ShowWarningMessage", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD)
		pHUD->ShowWarningMessage(EWarningMessages(message), text);

	return pH->EndFunction();
}

int CScriptBind_HUD::GetMapGridCoord(IFunctionHandler *pH, float x, float y)
{
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD)
	{
		Vec2i grid=pHUD->GetRadar()->GetMapGridPosition(x, y);
		return pH->EndFunction(grid.x, grid.y);
	}

	return pH->EndFunction();
}

int CScriptBind_HUD::OpenPDA(IFunctionHandler *pH, bool show, bool buyMenu)
{
	CoopAI::TraceScriptCall("HUD.OpenPDA", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(!pHUD)
		return pH->EndFunction();

	pHUD->ShowPDA(show, buyMenu);

	return pH->EndFunction();
}

int CScriptBind_HUD::ShowCaptureProgress(IFunctionHandler *pH, bool show)
{
	CoopAI::TraceScriptCall("HUD.ShowCaptureProgress", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->GetPowerStruggleHUD()->ShowCaptureProgress(show);

	return pH->EndFunction();
}

int CScriptBind_HUD::SetCaptureProgress(IFunctionHandler *pH, float progress)
{
	CoopAI::TraceScriptCall("HUD.SetCaptureProgress", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->GetPowerStruggleHUD()->SetCaptureProgress(progress);

	return pH->EndFunction();
}


int CScriptBind_HUD::SetCaptureContested(IFunctionHandler *pH, bool contested)
{
	CoopAI::TraceScriptCall("HUD.SetCaptureContested", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->GetPowerStruggleHUD()->SetCaptureContested(contested);

	return pH->EndFunction();
}


int CScriptBind_HUD::ShowConstructionProgress(IFunctionHandler *pH, bool show, bool queued, float constructionTime)
{
	CoopAI::TraceScriptCall("HUD.ShowConstructionProgress", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->GetPowerStruggleHUD()->ShowConstructionProgress(show, queued, constructionTime);

	return pH->EndFunction();
}

int CScriptBind_HUD::ShowReviveCycle(IFunctionHandler *pH, bool show)
{
	CoopAI::TraceScriptCall("HUD.ShowReviveCycle", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->ShowReviveCycle(show);

	return pH->EndFunction();
}

int CScriptBind_HUD::SpawnGroupInvalid(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.SpawnGroupInvalid", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if(pHUD && pHUD->GetPowerStruggleHUD())
		pHUD->SpawnPointInvalid();

	return pH->EndFunction();
}


int CScriptBind_HUD::FakeDeath(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.FakeDeath", pH);
	CHUD *pHUD = g_pGame->GetHUD();
	if (pHUD && !pHUD->IsFakeDead())
		pHUD->FakeDeath();

	return pH->EndFunction();
}

int CScriptBind_HUD::SetProgressBar(IFunctionHandler *pH, bool show, int progress, const char *text)
{
	CoopAI::TraceScriptCall("HUD.SetProgressBar", pH);
	if (CHUD *pHUD = g_pGame->GetHUD())
	{
		if (show)
			pHUD->ShowProgress(CLAMP(progress, 0, 100), true, 400, 200, text);
		else
			pHUD->ShowProgress();
	}

	return pH->EndFunction();
}

int CScriptBind_HUD::DisplayBigOverlayFlashMessage(IFunctionHandler *pH, const char *msg, float duration, int posX, int posY, Vec3 color)
{
	CoopAI::TraceScriptCall("HUD.DisplayBigOverlayFlashMessage", pH);
	if (CHUD *pHUD = g_pGame->GetHUD())
	{
		pHUD->DisplayBigOverlayFlashMessage(msg, duration, posX, posY, color);
	}
	return pH->EndFunction();
}

int CScriptBind_HUD::FadeOutBigOverlayFlashMessage(IFunctionHandler *pH)
{
	CoopAI::TraceScriptCall("HUD.FadeOutBigOverlayFlashMessage", pH);
	if (CHUD *pHUD = g_pGame->GetHUD())
	{
		pHUD->FadeOutBigOverlayFlashMessage();
	}
	return pH->EndFunction();
}

int CScriptBind_HUD::GetLastInGameSave(IFunctionHandler *pH)
{
	string *lastSave = g_pGame->GetMenu()->GetLastInGameSave();

	if (lastSave)
	{
		return pH->EndFunction(lastSave->c_str());
	}
	return pH->EndFunction();
}
