#ifndef _SuperIntelligence_ConversationCtrl_ConversationCtrl_h_
#define _SuperIntelligence_ConversationCtrl_ConversationCtrl_h_

// The chat GUI shared by SuperIntelligence (Playground, agent views) and PersonalIntelligence:
//   ChatStyle            colors and fonts (presets Classic, Flat, Dark)
//   ChatLayout           how messages are arranged: Pages, Bubbles, Log, Trace (agent steps)
//   ConversationView     one Conversation in a layout and style; streaming updates; message menu hook
//   AgentDashboardCtrl   tiled, read-only Trace views for live agent snapshots
//   ConversationCtrl     store tree + view + composer + generation (ChatCompletion), hooks for the host
//   AiProviderEditor     the AiProvider list editor (settings pages and dialogs)

#include <CtrlLib/CtrlLib.h>
#include <SuperIntelligence/Conversation/Conversation.h>
#include <atomic>
#include <memory>

NAMESPACE_UPP

#include "ChatStyle.h"
#include "ConversationView.h"
#include "AgentDashboard.h"
#include "ConvCtrl.h"
#include "ProviderEditor.h"

END_UPP_NAMESPACE

#endif
