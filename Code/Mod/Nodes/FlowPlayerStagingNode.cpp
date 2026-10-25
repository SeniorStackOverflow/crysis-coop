// -------------------------------------------------------------------------
// Crytek Source File.
// Copyright (C) Crytek GmbH, 2001-2008.
// -------------------------------------------------------------------------
#include "StdAfx.h"
#include "Game.h"
#include "Player.h"
#include "PlayerInput.h"
#include "PlayerMovementController.h"
#include "Nodes/G2FlowBaseNode.h"
#include "GameRules.h"
#include "CoopAI.h"
#include <map>

// the player a level graph means (Nodes/CoopFlowNodes.cpp): the local player,
// on the coop server the player that graph's Game:LocalPlayer chose
CActor* CoopGraphPlayer(IFlowGraph* pGraph);

namespace
{
	// Crysis Coop: the player each graph linked (Game:PlayerLink), unlinked
	// by that graph's Unlink. The graph's player is the one closest to the
	// graph's entity, chosen again twice a second: the Unlink went to
	// another player than the Link when somebody came closer meanwhile, the
	// linked one stayed linked for good
	std::map<IFlowGraph*, EntityId> s_coopLinked;
	// the same for the player each graph staged (Game:PlayerStaging)
	std::map<IFlowGraph*, EntityId> s_coopStaged;
}

// the player this graph staged or linked while he still is (Game:LocalPlayer
// keeps him as the graph's player meanwhile)
EntityId CoopGraphHeldPlayer(IFlowGraph* pGraph)
{
	IActorSystem* pActors = g_pGame->GetIGameFramework()->GetIActorSystem();
	std::map<IFlowGraph*, EntityId>::const_iterator itL = s_coopLinked.find(pGraph);
	if (itL != s_coopLinked.end())
		if (IActor* pActor = pActors->GetActor(itL->second))
			if (pActor->IsPlayer() && pActor->GetHealth() > 0 && pActor->GetLinkedEntity())
				return itL->second;
	std::map<IFlowGraph*, EntityId>::const_iterator itS = s_coopStaged.find(pGraph);
	if (itS != s_coopStaged.end())
		if (IActor* pActor = pActors->GetActor(itS->second))
			if (pActor->IsPlayer() && pActor->GetHealth() > 0 && static_cast<CPlayer*>(pActor)->IsStaged())
				return itS->second;
	return 0;
}

class CFlowPlayerStagingNode : public CFlowBaseNode
{
public:
	CFlowPlayerStagingNode( SActivationInfo * pActInfo )
	{
	}

	~CFlowPlayerStagingNode()
	{
	}

	/*
	IFlowNodePtr Clone( SActivationInfo * pActInfo )
	{
		return new CFlowPlayerStagingNode(pActInfo);
	}
	*/

	enum EInputPorts
	{
		EIP_Trigger = 0,
		EIP_LimitDir,
		EIP_LocalSpace,
		EIP_LimitYaw,
		EIP_LimitPitch,
		EIP_Lock,
		EIP_Stance,
	};

	enum EOutputPorts
	{
		EOP_Done = 0,
	};

	virtual void GetConfiguration(SFlowNodeConfig& config)
	{
		static const SInputPortConfig inputs[] = {
			InputPortConfig_Void  ("Trigger", _HELP("Trigger")),
			InputPortConfig<Vec3> ("ViewLimitDir", _HELP("ViewLimitDir")),
			InputPortConfig<bool> ("InLocalSpace", true, _HELP("ViewLimit Vector is in Local Space or World Space")),
			InputPortConfig<float>("ViewLimitYaw", _HELP("ViewLimitYaw (0.0=FreeLook, 0.001=Lock)")),
			InputPortConfig<float>("ViewLimitPitch", _HELP("ViewLimitPitch (0.0=Freelook, 0.001=Lock)")),
			InputPortConfig<bool> ("LockPlayer", false, _HELP("Lock the player's position")),
			InputPortConfig<int>( "TryStance", -1, _HELP("Try to set Stance on Locking [works only if Player was linked beforehand]"), 0, _UICONFIG("enum_int:<ignore>=-1,Stand=0,Crouch=1,Prone=2,Relaxed=3,Stealth=4,Swim=5,ZeroG=6")),
			{0}
		};
		static const SOutputPortConfig outputs[] = {
			OutputPortConfig_Void ("Done", _HELP("Trigger for Chaining")),
			{0}
		};
		config.pInputPorts = inputs;
		config.pOutputPorts = outputs;
		config.sDescription = _HELP("Staging of the Player - ViewLimits and Position Lock");
		config.SetCategory(EFLN_WIP);
	}

	virtual void ProcessEvent( EFlowEvent event, SActivationInfo *pActInfo )
	{
		switch (event)
		{
		case eFE_Initialize:
			// (a graph started again, at a level start or a load: whom it
			// staged before is no more its business)
			s_coopStaged.erase(pActInfo->pGraph);
			break;
		case eFE_Activate:
			if (IsPortActive(pActInfo, EIP_Trigger))
			{
				const Vec3& dir = GetPortVec3(pActInfo, EIP_LimitDir);
				const bool localSpace = GetPortBool(pActInfo, EIP_LocalSpace);
				const float rangeH = GetPortFloat(pActInfo, EIP_LimitYaw);
				const float rangeV = GetPortFloat(pActInfo, EIP_LimitPitch);
				// Crysis Coop: an unstage goes to the player this graph staged.
				// The graph's player (the closest one, not in a cutscene) is
				// chosen again twice a second, and staging (the view limits,
				// the "no_move" lock) acts on the local player only
				// (CPlayer::StagePlayer): Harbor's intro locked the host while
				// he was alone, at its end the companion had joined and the
				// unlock went to it - the host could not move again (the
				// user's game, 2026-10-24)
				CActor *pPlayerActor = CoopGraphPlayer(pActInfo->pGraph);
				if (gEnv->bServer && CoopAI::IsCoopSession())
				{
					const bool unstage = !GetPortBool(pActInfo, EIP_Lock) && (dir.len2() <= 0.01f || iszero(rangeH) || iszero(rangeV));
					std::map<IFlowGraph*, EntityId>::iterator itS = s_coopStaged.find(pActInfo->pGraph);
					if (unstage && itS != s_coopStaged.end())
					{
						IActor* pStaged = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(itS->second);
						if (pStaged && pStaged->IsPlayer())
							pPlayerActor = static_cast<CActor*>(pStaged);
						s_coopStaged.erase(itS);
					}
					else if (!unstage && pPlayerActor)
						s_coopStaged[pActInfo->pGraph] = pPlayerActor->GetEntityId();
				}
				if (pPlayerActor)
				{
					CPlayer::SStagingParams stagingParams;
					CPlayer* pPlayer = static_cast<CPlayer*> (pPlayerActor);
					if (dir.len2()>0.01f)
					{
						if (localSpace)
						{
							const Quat& viewQuat = pPlayer->GetViewQuatFinal(); // WC
							Vec3 dirWC = viewQuat * dir;
							stagingParams.vLimitDir = dirWC.GetNormalizedSafe(ZERO);
						}
						else
							stagingParams.vLimitDir = dir.GetNormalizedSafe(ZERO);
					}

					stagingParams.vLimitRangeH = DEG2RAD(rangeH);
					stagingParams.vLimitRangeV = DEG2RAD(rangeV);
					stagingParams.bLocked = GetPortBool(pActInfo, EIP_Lock);
					int stance = GetPortInt(pActInfo, EIP_Stance);
					if (stance < STANCE_NULL || stance >= STANCE_LAST)
					{
						stance = STANCE_NULL;
						GameWarning("[flow] PlayerStaging: stance=%d invalid", stance);
					}
					stagingParams.stance = (EStance) stance;

					bool bActive = (stagingParams.bLocked ||
						(!stagingParams.vLimitDir.IsZero() && 
						!iszero(stagingParams.vLimitRangeH) && 
						!iszero(stagingParams.vLimitRangeV)) );
					pPlayer->StagePlayer(bActive, &stagingParams);
					if (CoopAI::IsCoopSession())
					{
						CActor* pGraphPlayer = CoopGraphPlayer(pActInfo->pGraph);
						CryLogAlways("[CoopStage] %s %s (%s; the graph's player %s)", bActive ? "staged" : "unstaged", pPlayer->GetEntity()->GetName(),
							stagingParams.bLocked ? "locked" : bActive ? "view limits" : "free", pGraphPlayer ? pGraphPlayer->GetEntity()->GetName() : "-");
					}

					/*
					SActorParams* pActorParams = pPlayerActor->GetActorParams();
					if (pActorParams)
					{
						CPlayer* pPlayer = static_cast<CPlayer*> (pPlayerActor);
						if (dir.len2()>0.01f)
						{
							if (localSpace)
							{
								const Quat& viewQuat = pPlayer->GetViewQuatFinal(); // WC
								Vec3 dirWC = viewQuat * dir;
								pActorParams->vLimitDir = dirWC.GetNormalizedSafe(ZERO);
							}
							else
								pActorParams->vLimitDir = dir.GetNormalizedSafe(ZERO);
						}
						else 
							pActorParams->vLimitDir.zero();

						pActorParams->vLimitRangeH = DEG2RAD(rangeH);
						pActorParams->vLimitRangeV = DEG2RAD(rangeV);
						const bool bLock = GetPortBool(pActInfo, EIP_Lock);

						// AlexL 23/01/2007: disable this until we have a working solution to lock player movement (action filter)
						// SPlayerStats* pActorStats = static_cast<SPlayerStats*> (pPlayer->GetActorStats());
						// if (pActorStats)
						//	pActorStats->spectatorMode = bLock ? CActor::eASM_Cutscene : 0;
						IActionMapManager* pAmMgr = g_pGame->GetIGameFramework()->GetIActionMapManager();
						if (pAmMgr)
							pAmMgr->EnableFilter("no_move", bLock);

						if (bLock)
						{
							// CPlayerMovementController* pMC = static_cast<CPlayerMovementController*> (pPlayer->GetMovementController());
							// pMC->Reset();
							if(pPlayer->GetPlayerInput())
								pPlayer->GetPlayerInput()->Reset();
						}
					}
					*/
				}
				ActivateOutput(pActInfo, EOP_Done, false);
			}
			break;
		}
	}

	virtual void GetMemoryStatistics(ICrySizer * s)
	{
		s->Add(*this);
	}
};

class CFlowPlayerLinkNode : public CFlowBaseNode
{
public:
	CFlowPlayerLinkNode( SActivationInfo * pActInfo )
	{
	}

	~CFlowPlayerLinkNode()
	{
	}

	enum EInputPorts
	{
		EIP_Link = 0,
		EIP_Unlink,
		EIP_Target,
		EIP_DrawPlayer,
		EIP_KeepTransform,
	};

	enum EOutputPorts
	{
		EOP_Linked = 0,
		EOP_Unlinked,
	};

	virtual void GetConfiguration(SFlowNodeConfig& config)
	{
		static const SInputPortConfig inputs[] = {
			InputPortConfig_Void  ("Link", _HELP("Link the Player to Target Entity")),
			InputPortConfig_Void  ("Unlink", _HELP("Unlink the Player (from any Entity)")),
			InputPortConfig<EntityId> ("Target", _HELP("Target Entity Id") ),
			InputPortConfig<int>  ("DrawPlayer", 0, _HELP("Draw the Player"), 0, _UICONFIG("enum_int:NoChange=0,Hide=-1,Show=1") ),
			InputPortConfig<bool> ("KeepTransfromDetach", true, _HELP("Keep Transformation on Detach")),
			{0}
		};
		static const SOutputPortConfig outputs[] = {
			OutputPortConfig_Void ("Linked", _HELP("Trigger if Linked")),
			OutputPortConfig_Void ("Unlinked", _HELP("Trigger if Unlinked")),
			{0}
		};
		config.pInputPorts = inputs;
		config.pOutputPorts = outputs;
		config.sDescription = _HELP("Linking the Player to an Entity (with FreeLook)");
		config.SetCategory(EFLN_WIP);
	}

	virtual void ProcessEvent( EFlowEvent event, SActivationInfo *pActInfo )
	{
		switch (event)
		{
		case eFE_Initialize:
			s_coopLinked.erase(pActInfo->pGraph);
			break;
		case eFE_Activate:
			const int nDrawPlayer = GetPortInt(pActInfo, EIP_DrawPlayer);
			if (IsPortActive(pActInfo, EIP_Link))
			{
				IEntity* pEntity = gEnv->pEntitySystem->GetEntity(GetPortEntityId(pActInfo, EIP_Target));
				if (pEntity)
				{
					CActor *pPlayerActor = CoopGraphPlayer(pActInfo->pGraph);
					if (pPlayerActor)
					{
						SActorStats* pActorStats = pPlayerActor->GetActorStats();
						if (pActorStats)
						{
							if (nDrawPlayer == -1)
								pActorStats->isHidden = true;
							else if (nDrawPlayer == 1)
								pActorStats->isHidden = false;
						}
						pPlayerActor->LinkToEntity(pEntity->GetId());
						if (gEnv->bServer && CoopAI::IsCoopSession())
						{
							s_coopLinked[pActInfo->pGraph] = pPlayerActor->GetEntityId();
							CryLogAlways("[CoopStage] linked %s to %s", pPlayerActor->GetEntity()->GetName(), pEntity->GetName());
						}
						ActivateOutput(pActInfo, EOP_Linked, true);
					}
				}
			}
			if (IsPortActive(pActInfo, EIP_Unlink))
			{
				// (the player this graph linked, while he is still linked)
				CActor *pPlayerActor = 0;
				std::map<IFlowGraph*, EntityId>::iterator itL = s_coopLinked.find(pActInfo->pGraph);
				if (itL != s_coopLinked.end())
				{
					IActor* pLinked = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(itL->second);
					if (pLinked && pLinked->IsPlayer() && pLinked->GetLinkedEntity())
						pPlayerActor = static_cast<CActor*>(pLinked);
					s_coopLinked.erase(itL);
				}
				if (!pPlayerActor)
					pPlayerActor = CoopGraphPlayer(pActInfo->pGraph);
				if (pPlayerActor)
				{
					SActorStats* pActorStats = pPlayerActor->GetActorStats();
					if (pActorStats)
					{
						if (nDrawPlayer == -1)
							pActorStats->isHidden = true;
						else if (nDrawPlayer == 1)
							pActorStats->isHidden = false;
					}
					pPlayerActor->LinkToEntity(0, GetPortBool(pActInfo, EIP_KeepTransform));
					if (CoopAI::IsCoopSession())
						CryLogAlways("[CoopStage] unlinked %s", pPlayerActor->GetEntity()->GetName());
					// a joined player: his own machine puts him where the link left him
					if (gEnv->bServer && pPlayerActor->GetChannelId() && pPlayerActor != gEnv->pGame->GetIGameFramework()->GetClientActor())
						if (CGameRules* pRules = g_pGame->GetGameRules())
						{
							IEntity* pPlayerEntity = pPlayerActor->GetEntity();
							pRules->MovePlayer(pPlayerActor, pPlayerEntity->GetWorldPos(), Ang3(pPlayerEntity->GetWorldRotation()));
						}
					ActivateOutput(pActInfo, EOP_Unlinked, true);
				}
			}
			break;
		}
	}

	virtual void GetMemoryStatistics(ICrySizer * s)
	{
		s->Add(*this);
	}
};

REGISTER_FLOW_NODE_SINGLETON("Game:PlayerStaging", CFlowPlayerStagingNode);
REGISTER_FLOW_NODE_SINGLETON("Game:PlayerLink", CFlowPlayerLinkNode);

