#ifndef _SweAgent_SweAgent_h_
#define _SweAgent_SweAgent_h_

#include <Core/Core.h>
#include <SuperIntelligence/Conversation/Conversation.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <memory>
#include <thread>
#include <vector>

NAMESPACE_UPP

#include "Types.h"
#include "Config.h"
#include "TtyChannel.h"
#include "Tool.h"
#include "Todo.h"
#include "LoopDetection.h"
#include "SessionStore.h"
#include "CronScheduler.h"
#include "ProfileStore.h"
#include "Skills.h"
#include "EconFeedTool.h"
#include "MemoryTool.h"
#include "ContextBoard.h"
#include "BoardTool.h"
#include "PromptStore.h"
#include "PlansTool.h"
#include "WebSearch.h"
#include "McpClient.h"
#include "LspClient.h"
#include "LspTool.h"
#include "GitTool.h"
#include "Provider.h"
#include "AuthStore.h"
#include "Agent.h"
#include "ApprovalPolicy.h"
#include "AgentSessionRuntime.h"
#include "TeamRunner.h"
#include "SwarmOrchestrator.h"
#include "PeekNotes.h"
#include "AgentCli.h"
#include "AgentWebServer.h"

END_UPP_NAMESPACE

#endif
