// Crysis Coop: flow nodes the campaign levels use to mean "the player".
//
// Game:LocalPlayer replaces CryAction's node of the same name (same ports).
// In single player and on clients it is the local player, as before. On the
// coop server it is the player closest to the graph's entity (the trigger,
// spawn point, objective... the graph belongs to), so distance checks and
// "who entered" comparisons of the level scripts work for every player and
// not only for the host.
#include "StdAfx.h"
#include "Game.h"
#include "Nodes/G2FlowBaseNode.h"
#include "CoopAI.h"
#include "CoopSave.h"
#include "Actor.h"
#include "GameRules.h"
#include "IEntityProxy.h"
#include <set>

// the player a graph staged or linked and still holds (FlowPlayerStagingNode.cpp)
EntityId CoopGraphHeldPlayer(IFlowGraph* pGraph);

class CFlowNode_CoopLocalPlayer : public CFlowBaseNode
{
public:
	CFlowNode_CoopLocalPlayer(SActivationInfo* pActInfo) : m_output(0), m_timer(0.0f), m_edgesChecked(false) {}

	IFlowNodePtr Clone(SActivationInfo* pActInfo)
	{
		return new CFlowNode_CoopLocalPlayer(pActInfo);
	}

	void GetConfiguration(SFlowNodeConfig& config)
	{
		static const SInputPortConfig in_ports[] =
		{
			{0}
		};
		static const SOutputPortConfig out_ports[] =
		{
			OutputPortConfig<EntityId>("entityId", _HELP("Player id (coop server: the player closest to the graph's entity)")),
			{0}
		};
		config.pInputPorts = in_ports;
		config.pOutputPorts = out_ports;
		config.sDescription = _HELP("Local player; in coop the player closest to the graph entity");
		config.SetCategory(EFLN_APPROVED);
	}

	void ProcessEvent(EFlowEvent event, SActivationInfo* pActInfo)
	{
		switch (event)
		{
		case eFE_Initialize:
			{
				static bool s_logged = false;
				if (!s_logged)
				{
					s_logged = true;
					CryLogAlways("[CoopFlow] Game:LocalPlayer: coop version active");
				}
			}
			m_output = 0;
			m_timer = 0.0f;
			pActInfo->pGraph->SetRegularlyUpdated(pActInfo->myID, true);
			break;
		case eFE_Update:
			{
				const bool coop = gEnv->bServer && CoopAI::IsCoopSession();
				if (coop && !m_edgesChecked)
				{
					m_edgesChecked = true;
					UnlinkVectorInputs(pActInfo);
					UnlinkDialogActors(pActInfo);
				}
				if (coop)
				{
					SetDialogActors(pActInfo);
					// re-evaluated twice a second: the closest player may change
					m_timer -= gEnv->pTimer->GetFrameTime();
					if (m_output && m_timer > 0.0f)
						break;
					m_timer = 0.5f;
				}
				const EntityId id = coop ? CoopPlayer(pActInfo) : LocalPlayer();
				if (id && id != m_output)
				{
					if (m_output && coop)
					{
						IEntity* pFrom = gEnv->pEntitySystem->GetEntity(m_output);
						IEntity* pTo = gEnv->pEntitySystem->GetEntity(id);
						IEntity* pGraphEntity = gEnv->pEntitySystem->GetEntity(pActInfo->pGraph->GetGraphEntity(0));
						CoopAI::Trace("FLOWPLAYER %s: %s -> %s", pGraphEntity ? pGraphEntity->GetName() : "<no entity>",
							pFrom ? pFrom->GetName() : "-", pTo ? pTo->GetName() : "-");
					}
					m_output = id;
					ActivateOutput(pActInfo, 0, id);
				}
				// single player / client: once, like CryAction's node
				if (id && !coop)
					pActInfo->pGraph->SetRegularlyUpdated(pActInfo->myID, false);
			}
			break;
		}
	}

	virtual void GetMemoryStatistics(ICrySizer* s)
	{
		s->Add(*this);
	}

private:
	static EntityId LocalPlayer()
	{
		IActor* pActor = g_pGame->GetIGameFramework()->GetClientActor();
		return pActor ? pActor->GetEntityId() : 0;
	}

	// the living player closest to the graph's entity; the current one is kept
	// unless another is clearly closer (10 m), so the output does not flicker
	EntityId CoopPlayer(SActivationInfo* pActInfo) const
	{
		const EntityId host = LocalPlayer();
		// (a player this graph holds - staged or linked by it - stays its
		// player till it lets him go: every node of the scene acts on him.
		// Fleet's suit upgrade links the host to the chair for 129 s, no
		// cutscene; a friend walking nearer took the graph's player and the
		// collider the scene gives back at its end went to him, a review)
		if (const EntityId held = CoopGraphHeldPlayer(pActInfo->pGraph))
			return held;
		IEntity* pGraphEntity = gEnv->pEntitySystem->GetEntity(pActInfo->pGraph->GetGraphEntity(0));
		if (!pGraphEntity)
			return m_output ? m_output : host;
		const Vec3 center = pGraphEntity->GetWorldPos();
		float current = 1e9f;
		float best = 1e9f;
		EntityId bestId = 0;
		IActorIteratorPtr pIt = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
		while (IActor* pActor = pIt->Next())
		{
			// (a player watching a cutscene is still in the world: Harbor's
			// intro took the host's collider away and gave it back to the
			// companion, who had joined meanwhile and was the only one not
			// in a spectator mode - the host walked on the air at the
			// intro's height from then on, the user's game of 2026-10-25)
			const uint8 spectator = static_cast<CActor*>(pActor)->GetSpectatorMode();
			if (!pActor->IsPlayer() || pActor->GetHealth() <= 0 || (spectator != CActor::eASM_None && spectator != CActor::eASM_Cutscene))
				continue;
			const float d = (pActor->GetEntity()->GetWorldPos() - center).GetLength();
			if (pActor->GetEntityId() == m_output)
				current = d;
			if (d < best)
			{
				best = d;
				bestId = pActor->GetEntityId();
			}
		}
		if (!bestId)
			return m_output ? m_output : host;
		if (m_output && current < 1e8f && best > current - 10.0f)
			return m_output;
		return bestId;
	}

	// A few level graphs also feed the player id into a vector input (Harbor:
	// Hut_Guy_on_top links it to Entity:EntityPos "pos", which then puts the
	// player at (30583,30583,30583)). In single player that happens once, at
	// the start, and the intro puts the player back; here the output is sent
	// again whenever another player becomes the closest one, so the players
	// were thrown out of the map in turns. An id is never a position: those
	// links are removed.
	void UnlinkVectorInputs(SActivationInfo* pActInfo)
	{
		IFlowGraph* pGraph = pActInfo->pGraph;
		std::vector<IFlowEdgeIterator::Edge> bad;
		IFlowEdgeIteratorPtr pIt = pGraph->CreateEdgeIterator();
		IFlowEdgeIterator::Edge edge;
		while (pIt->Next(edge))
		{
			if (edge.fromNodeId != pActInfo->myID || edge.fromPortId != 0)
				continue;
			const TFlowInputData* pData = pGraph->GetInputValue(edge.toNodeId, edge.toPortId);
			if (pData && pData->GetType() == eFDT_Vec3)
				bad.push_back(edge);
		}
		IEntity* pGraphEntity = gEnv->pEntitySystem->GetEntity(pGraph->GetGraphEntity(0));
		for (size_t i = 0; i < bad.size(); ++i)
		{
			pGraph->UnlinkNodes(SFlowAddress(bad[i].fromNodeId, bad[i].fromPortId, true), SFlowAddress(bad[i].toNodeId, bad[i].toPortId, false));
			CryLogAlways("[CoopFlow] %s: player id no longer fed into %s input %d (a position)",
				pGraphEntity ? pGraphEntity->GetName() : "<no entity>", pGraph->GetNodeTypeName(bad[i].toNodeId), (int)bad[i].toPortId);
		}
	}

	// The dialogs' speaker is the host. The level's radio talk takes "the
	// player" as its actor; the closest player to the graph's entity - the
	// dialogs' triggers at the level's start, Tank: 450-1200 m behind the
	// fights - was often the companion trailing behind. A line then played at
	// him, far away and not head-relative (only the local player's lines are),
	// so the host did not hear it, and CryAction ends a dialog at once when an
	// actor's health is 0: every time the companion went down (the user's game
	// of 2026-11-02, "dialogs cut off, some never played"). The host hears the
	// story; the friends get each of its lines anyway (CoopSendVoice).
	// (testing: COOP_TEST_OLD_DIALOG=1 in the environment: the closest player)
	void UnlinkDialogActors(SActivationInfo* pActInfo)
	{
		if (getenv("COOP_TEST_OLD_DIALOG"))
			return;
		IFlowGraph* pGraph = pActInfo->pGraph;
		IFlowEdgeIteratorPtr pIt = pGraph->CreateEdgeIterator();
		IFlowEdgeIterator::Edge edge;
		while (pIt->Next(edge))
		{
			const char* type = edge.fromNodeId == pActInfo->myID && edge.fromPortId == 0 ? pGraph->GetNodeTypeName(edge.toNodeId) : 0;
			if (type && !stricmp(type, "Dialog:PlayDialog"))
				m_dialogPorts.push_back(SFlowAddress(edge.toNodeId, edge.toPortId, false));
		}
		for (size_t i = 0; i < m_dialogPorts.size(); ++i)
			pGraph->UnlinkNodes(SFlowAddress(pActInfo->myID, 0, true), m_dialogPorts[i]);
		if (!m_dialogPorts.empty())
		{
			IEntity* pGraphEntity = gEnv->pEntitySystem->GetEntity(pGraph->GetGraphEntity(0));
			CryLogAlways("[CoopFlow] %s: %d dialog actor(s) are the host", pGraphEntity ? pGraphEntity->GetName() : "<no entity>", (int)m_dialogPorts.size());
		}
	}

	// (each update: a load puts the saved ids back. The host down: a living
	// player, or each dialog starting meanwhile would end at once - and the next
	// one waiting after it)
	void SetDialogActors(SActivationInfo* pActInfo)
	{
		if (m_dialogPorts.empty())
			return;
		IActor* pHost = g_pGame->GetIGameFramework()->GetClientActor();
		EntityId speaker = pHost && pHost->GetHealth() > 0 ? pHost->GetEntityId() : 0;
		if (!speaker)
		{
			// (the closest living player, chosen twice a second)
			IActor* pOutput = m_output ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(m_output) : 0;
			speaker = pOutput && pOutput->GetHealth() > 0 ? m_output : CoopPlayer(pActInfo);
		}
		for (size_t i = 0; speaker && i < m_dialogPorts.size(); ++i)
		{
			const TFlowInputData* pData = pActInfo->pGraph->GetInputValue(m_dialogPorts[i].node, m_dialogPorts[i].port);
			EntityId now = 0;
			if (!pData || !pData->GetValueWithConversion(now) || now != speaker)
				pActInfo->pGraph->SetInputValue(m_dialogPorts[i].node, m_dialogPorts[i].port, TFlowInputData(speaker));
		}
	}

public:
	EntityId GetOutput() const { return m_output; }

private:
	EntityId m_output;
	float m_timer;
	bool m_edgesChecked;
	std::vector<SFlowAddress> m_dialogPorts;     // Dialog:PlayDialog actors fed the host
};

REGISTER_FLOW_NODE("Game:LocalPlayer", CFlowNode_CoopLocalPlayer);

// The player a level graph means. Single player and clients: the local
// player. Coop server: the player that graph's Game:LocalPlayer chose (the
// one closest to the graph's entity, i.e. who walked into the trigger), so
// Game:PlayerLink / Game:PlayerStaging act on the same player as the beams
// and dialogs of that graph, not always on the host.
CActor* CoopGraphPlayer(IFlowGraph* pGraph)
{
	IGameFramework* pFramework = g_pGame->GetIGameFramework();
	CActor* pLocal = static_cast<CActor*>(pFramework->GetClientActor());
	if (!pGraph || !gEnv->bServer || !CoopAI::IsCoopSession())
		return pLocal;
	IFlowNodeIteratorPtr pIt = pGraph->CreateNodeIterator();
	TFlowNodeId id;
	while (IFlowNodeData* pData = pIt->Next(id))
	{
		const char* type = pGraph->GetNodeTypeName(id);
		if (!type || stricmp(type, "Game:LocalPlayer"))
			continue;
		const EntityId playerId = static_cast<CFlowNode_CoopLocalPlayer*>(pData->GetNode())->GetOutput();
		if (IActor* pActor = playerId ? pFramework->GetIActorSystem()->GetActor(playerId) : 0)
			if (pActor->IsPlayer())
				return static_cast<CActor*>(pActor);
	}
	return pLocal;
}

// Mission:EndLevelNew replaces CryAction's node too (its configuration, so the
// ports are the same). CryAction's node ends the level by running the
// gamerules' EndLevel and then loading the next single player level itself;
// in coop that load closes the network session: the host ends up alone in the
// single player campaign and the other players are disconnected. On the coop
// server only the gamerules' EndLevel runs (it changes to the next coop map,
// the clients follow); on a coop client nothing happens (the server ends the
// level). Everywhere else an instance of CryAction's node does the work.
namespace
{
	IFlowNodePtr s_pOriginalEndLevel;
	IFlowNodePtr s_pOriginalSaveGame;

	IFlowNodePtr CaptureOriginal(IFlowSystem* pFlow, const char* type)
	{
		const TFlowNodeTypeId typeId = pFlow->GetTypeId(type);
		IFlowGraphPtr pGraph = typeId != InvalidFlowNodeTypeId ? pFlow->CreateFlowGraph() : IFlowGraphPtr();
		const TFlowNodeId id = pGraph ? pGraph->CreateNode(typeId, "CoopOriginal") : InvalidFlowNodeId;
		IFlowNodeData* pData = id != InvalidFlowNodeId ? pGraph->GetNodeData(id) : 0;
		IFlowNodePtr pNode = pData ? pData->GetNode() : 0;
		CryLogAlways("[CoopFlow] %s: CryAction's node %s", type, pNode ? "kept for single player" : "NOT FOUND");
		return pNode;
	}

	int FindInputPort(IFlowNode* pNode, const char* name)
	{
		SFlowNodeConfig config;
		pNode->GetConfiguration(config);
		for (int i = 0; config.pInputPorts && config.pInputPorts[i].name; ++i)
			if (!stricmp(config.pInputPorts[i].name, name))
				return i;
		return -1;
	}
}

void CoopCaptureOriginalFlowNodes(IFlowSystem* pFlow)
{
	s_pOriginalEndLevel = CaptureOriginal(pFlow, "Mission:EndLevelNew");
	s_pOriginalSaveGame = CaptureOriginal(pFlow, "System:SaveGame");
}

class CFlowNode_CoopEndLevel : public CFlowBaseNode
{
public:
	CFlowNode_CoopEndLevel(SActivationInfo* pActInfo)
	{
		if (s_pOriginalEndLevel)
			m_pOriginal = s_pOriginalEndLevel->Clone(pActInfo);
	}

	IFlowNodePtr Clone(SActivationInfo* pActInfo)
	{
		return new CFlowNode_CoopEndLevel(pActInfo);
	}

	void GetConfiguration(SFlowNodeConfig& config)
	{
		if (s_pOriginalEndLevel)
		{
			s_pOriginalEndLevel->GetConfiguration(config);
			return;
		}
		static const SInputPortConfig in_ports[] =
		{
			InputPortConfig_Void("Trigger", _HELP("Finish the current mission (go to next level)")),
			InputPortConfig<string>("NextLevel", _HELP("Which level is the next level?")),
			{0}
		};
		static const SOutputPortConfig out_ports[] =
		{
			{0}
		};
		config.pInputPorts = in_ports;
		config.pOutputPorts = out_ports;
		config.SetCategory(EFLN_APPROVED);
	}

	bool SerializeXML(SActivationInfo* pActInfo, const XmlNodeRef& root, bool reading)
	{
		return m_pOriginal ? m_pOriginal->SerializeXML(pActInfo, root, reading) : true;
	}

	void Serialize(SActivationInfo* pActInfo, TSerialize ser)
	{
		if (m_pOriginal)
			m_pOriginal->Serialize(pActInfo, ser);
	}

	void ProcessEvent(EFlowEvent event, SActivationInfo* pActInfo)
	{
		if (!CoopAI::IsCoopSession())
		{
			if (m_pOriginal)
				m_pOriginal->ProcessEvent(event, pActInfo);
			return;
		}
		if (event != eFE_Activate || !gEnv->bServer)
			return;
		SFlowNodeConfig config;
		GetConfiguration(config);
		int trigger = -1, next = -1;
		for (int i = 0; config.pInputPorts && config.pInputPorts[i].name; ++i)
			if (!stricmp(config.pInputPorts[i].name, "Trigger"))
				trigger = i;
			else if (!stricmp(config.pInputPorts[i].name, "NextLevel"))
				next = i;
		if (trigger < 0 || !IsPortActive(pActInfo, trigger))
			return;
		string nextLevel;
		if (next >= 0)
			pActInfo->pInputPorts[next].GetValueWithConversion(nextLevel);
		CGameRules* pGameRules = g_pGame->GetGameRules();
		IScriptTable* pScript = pGameRules ? pGameRules->GetEntity()->GetScriptTable() : 0;
		CryLogAlways("[CoopFlow] Mission:EndLevelNew: level end, next level '%s' (coop map change)", nextLevel.c_str());
		if (!pScript)
			return;
		SmartScriptTable params(gEnv->pScriptSystem);
		if (!nextLevel.empty())
			params->SetValue("nextlevel", nextLevel.c_str());
		Script::CallMethod(pScript, "EndLevel", params);
	}

	virtual void GetMemoryStatistics(ICrySizer* s)
	{
		s->Add(*this);
	}

private:
	IFlowNodePtr m_pOriginal;
};

REGISTER_FLOW_NODE("Mission:EndLevelNew", CFlowNode_CoopEndLevel);

namespace
{
	// testing: env COOP_TEST_OLD_SAVEDONE=1 = no SaveDone from a coop
	// checkpoint and none sent on after a load (as before 2026-11-04)
	bool OldSaveDone()
	{
		static const bool s_old = getenv("COOP_TEST_OLD_SAVEDONE") != 0;
		return s_old;
	}

	int FindOutputPort(const SFlowNodeConfig& config, const char* name)
	{
		for (int i = 0; config.pOutputPorts && config.pOutputPorts[i].name; ++i)
			if (!stricmp(config.pOutputPorts[i].name, name))
				return i;
		return -1;
	}

	int FindInputPortOf(const SFlowNodeConfig& config, const char* name)
	{
		for (int i = 0; config.pInputPorts && config.pInputPorts[i].name; ++i)
			if (!stricmp(config.pInputPorts[i].name, name))
				return i;
		return -1;
	}
}

// System:SaveGame (the campaign's checkpoints) replaces CryAction's node the
// same way. In coop CryAction's node does nothing (autosave is off: a single
// player save cannot be made or loaded from a network game as it is); on the
// coop server the checkpoint goes to CoopSave, which saves the progress.
//
// Its SaveDone goes on at once, as CryAction's node does it (CryAction.dll
// 0x30600CA3: after its SaveGame call, also when autosave is off, true). Some
// levels go on from there: Mine's office objective is completed by Mine_04's
// SaveDone (and Strickland speaks, the hostages' place comes), Mine_03/05/06/
// 10/11 start dialogs, Mine_14 the next objective, Fleet_07 the hangar's lift,
// Fleet_11/12 the hunter fight's tokens and objective. Without it they never
// came in coop (the user's Mine game, 2026-11-04). In single player the save is
// written at the frame's end, so what SaveDone started is in it (a delay still
// running); the coop save comes a moment later (CoopSave::Update), with the
// same result: what SaveDone started is in it, running or done.
class CFlowNode_CoopSaveGame : public CFlowBaseNode
{
public:
	CFlowNode_CoopSaveGame(SActivationInfo* pActInfo)
	{
		if (s_pOriginalSaveGame)
			m_pOriginal = s_pOriginalSaveGame->Clone(pActInfo);
	}

	IFlowNodePtr Clone(SActivationInfo* pActInfo)
	{
		return new CFlowNode_CoopSaveGame(pActInfo);
	}

	void GetConfiguration(SFlowNodeConfig& config)
	{
		if (s_pOriginalSaveGame)
		{
			s_pOriginalSaveGame->GetConfiguration(config);
			return;
		}
		static const SInputPortConfig in_ports[] =
		{
			InputPortConfig_Void("Save", _HELP("Save the game")),
			InputPortConfig_Void("Load", _HELP("Load the game")),
			InputPortConfig<string>("Name", _HELP("Name of SaveGame to save/load")),
			{0}
		};
		static const SOutputPortConfig out_ports[] =
		{
			{0}
		};
		config.pInputPorts = in_ports;
		config.pOutputPorts = out_ports;
		config.SetCategory(EFLN_APPROVED);
	}

	bool SerializeXML(SActivationInfo* pActInfo, const XmlNodeRef& root, bool reading)
	{
		return m_pOriginal ? m_pOriginal->SerializeXML(pActInfo, root, reading) : true;
	}

	void Serialize(SActivationInfo* pActInfo, TSerialize ser)
	{
		if (m_pOriginal)
			m_pOriginal->Serialize(pActInfo, ser);
	}

	void ProcessEvent(EFlowEvent event, SActivationInfo* pActInfo)
	{
		if (!CoopAI::IsCoopSession())
		{
			if (m_pOriginal)
				m_pOriginal->ProcessEvent(event, pActInfo);
			return;
		}
		if (event != eFE_Activate || !gEnv->bServer)
			return;
		const int save = FindInputPort(this, "Save"), name = FindInputPort(this, "Name");
		if (save < 0 || !IsPortActive(pActInfo, save))
			return;
		string checkpoint;
		if (name >= 0)
			pActInfo->pInputPorts[name].GetValueWithConversion(checkpoint);
		CoopSave::RequestCheckpoint(checkpoint.c_str());
		if (OldSaveDone())
			return;
		SFlowNodeConfig config;
		GetConfiguration(config);
		const int done = FindOutputPort(config, "SaveDone");
		if (done < 0)
			return;
		const bool leadsOn = pActInfo->pGraph->IsOutputConnected(SFlowAddress(pActInfo->myID, (TFlowPortId)done, true));
		ActivateOutput(pActInfo, done, true);
		if (leadsOn)
			CryLogAlways("[CoopFlow] checkpoint %s: SaveDone (the level goes on from it)", checkpoint.c_str());
	}

	virtual void GetMemoryStatistics(ICrySizer* s)
	{
		s->Add(*this);
	}

private:
	IFlowNodePtr m_pOriginal;
};

REGISTER_FLOW_NODE("System:SaveGame", CFlowNode_CoopSaveGame);

// A checkpoint saved before its node sent SaveDone (the mod before
// 2026-11-04): what SaveDone starts is not in the save, and a load of it
// never brought it (the Mine office objective stayed open). After such a
// load: SaveDone of the checkpoint's own node(s), as if just reached. Only
// nodes whose SaveDone leads somewhere; returns how many.
int CoopFlowResendSaveDone(const char* checkpoint)
{
	if (OldSaveDone() || !checkpoint || !checkpoint[0] || !gEnv->bServer)
		return 0;
	IFlowSystem* pFlow = g_pGame->GetIGameFramework()->GetIFlowSystem();
	const TFlowNodeTypeId type = pFlow ? pFlow->GetTypeId("System:SaveGame") : InvalidFlowNodeTypeId;
	if (type == InvalidFlowNodeTypeId)
		return 0;
	int sent = 0;
	std::set<IFlowGraph*> seen;
	IEntityItPtr pIt = gEnv->pEntitySystem->GetEntityIterator();
	pIt->MoveFirst();
	while (IEntity* pEntity = pIt->Next())
	{
		IEntityFlowGraphProxy* pProxy = static_cast<IEntityFlowGraphProxy*>(pEntity->GetProxy(ENTITY_PROXY_FLOWGRAPH));
		IFlowGraph* pGraph = pProxy ? pProxy->GetFlowGraph() : 0;
		if (!pGraph || !seen.insert(pGraph).second)
			continue;
		IFlowNodeIteratorPtr pNodes = pGraph->CreateNodeIterator();
		if (!pNodes)
			continue;
		TFlowNodeId id = InvalidFlowNodeId;
		while (pNodes->Next(id))
		{
			if (pGraph->GetNodeTypeId(id) != type)
				continue;
			SFlowNodeConfig config;
			pGraph->GetNodeConfiguration(id, config);
			const int namePort = FindInputPortOf(config, "Name"), done = FindOutputPort(config, "SaveDone");
			const TFlowInputData* pName = namePort >= 0 ? pGraph->GetInputValue(id, (TFlowPortId)namePort) : 0;
			string name;
			if (!pName || done < 0 || !pName->GetValueWithConversion(name) || stricmp(name.c_str(), checkpoint))
				continue;
			const SFlowAddress out(id, (TFlowPortId)done, true);
			if (!pGraph->IsOutputConnected(out))
				continue;
			pGraph->ActivatePort(out, true);
			++sent;
			CryLogAlways("[CoopFlow] checkpoint %s: SaveDone sent on in %s's graph (node %u)", checkpoint, pEntity->GetName(), (unsigned)id);
		}
	}
	return sent;
}
