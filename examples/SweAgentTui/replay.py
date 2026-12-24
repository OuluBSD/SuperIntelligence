#!/usr/bin/env python3
"""Capture two deterministic fake-agent terminal interactions in private tmux servers."""
import argparse
import shutil
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import time
import re

parser = argparse.ArgumentParser()
parser.add_argument('binary', type=Path, help='built SweAgentTui executable')
parser.add_argument('--sessions', action='store_true', help='exercise two runtime-backed sessions')
parser.add_argument('--viewport', action='store_true', help='exercise long-history snapshot following')
parser.add_argument('--markdown', action='store_true', help='exercise partial and completed streamed Markdown')
parser.add_argument('--negative', action='store_true', help='ensure user text cannot impersonate assistant styles')
parser.add_argument('--start-flow', action='store_true',
                    help='walk welcome, vendor, key, help and session list at 104x54, then relaunch twice')
parser.add_argument('--thread-list', action='store_true',
                    help='walk the noctium thread list at 104x54: new, search, archive, unarchive, configuration')
parser.add_argument('--thread-view', action='store_true',
                    help='walk the noctium thread view at 104x54: tips, send, popups, tokens, rename, workspace')
parser.add_argument('--config', action='store_true',
                    help='walk the noctium configuration menus at 104x54: LLM config, model chooser, preferences, security')
parser.add_argument('--tools', action='store_true',
                    help='walk tool approvals at 104x54: approve, deny, then Security approvals off')
parser.add_argument('--noctium-flow', action='store_true',
                    help='walk the whole noctium flow in one run at 104x54, from the welcome popup to ESC quit')
parser.add_argument('--kilo-transcript', action='store_true',
                    help='the styled transcript (kilo look): Markdown, Thought and tool blocks, scanner, exit summary')
parser.add_argument('--kilo-composer', action='store_true',
                    help='the kilo composer: slash popup, /compact, Tab modes, ! shell mode, copy on select, pickers')
parser.add_argument('--session-actions', action='store_true',
                    help='the thread list actions at 104x54: delete (confirm, refused while running), move to another '
                         'workspace folder; with picker panels (kilo) the threads picker: ctrl+d twice, ctrl+r, open')
parser.add_argument('--theme', choices=('noctium', 'kilo'),
                    help='run the app with this theme (truecolor); color checks read its roles from --dump-theme')
parser.add_argument('--captures', type=Path, default=Path.home() / 'noctium-captures',
                    help='noctium reference captures for --start-flow (skipped if missing)')
args = parser.parse_args()
if sum((args.sessions, args.viewport, args.markdown, args.negative, args.start_flow, args.thread_list,
        args.thread_view, args.config, args.tools, args.noctium_flow, args.kilo_transcript, args.kilo_composer,
        args.session_actions)) > 1:
    parser.error('--sessions, --viewport, --markdown, --negative, --start-flow, --thread-list, --thread-view, '
                 '--config, --tools, --noctium-flow, --kilo-transcript, --kilo-composer and --session-actions '
                 'are separate cases')
KILO = args.kilo_transcript
KC = args.kilo_composer
SA = args.session_actions
WIDE = (args.start_flow or args.thread_list or args.thread_view or args.config or args.tools or args.noctium_flow or KILO or
        KC or SA)
# Every variant names its theme explicitly now that the binary defaults to kilo: the noctium
# flow and the session actions are noctium references, the kilo flows run kilo, --theme wins.
THEME = args.theme or ('kilo' if KILO or KC else 'noctium')
WIDTH, HEIGHT = (104, 54) if WIDE else (80, 25)
# A fake key: it must never appear on screen or in any capture.
FAKE_KEY = 'sk-or-v1-FAKE-replay-0123456789abcdef'
binary = args.binary.resolve(strict=True)
# The one role table: the expected colors and attributes of the theme in use, as the
# binary exports them. No colors are written here per theme.
_THEME_JSON = json.loads(subprocess.check_output([str(binary), '--dump-theme', THEME or 'noctium'],
                                                 stdin=subprocess.DEVNULL))
ROLES = _THEME_JSON['roles']
# The presentation flags of the same table: markdown_literal (noctium's literal Markdown with
# "You:"/"Octium:" labels), collapsible_blocks, message_panels, scanner.
FLAGS = _THEME_JSON.get('flags', {})
PANELS = FLAGS.get('message_panels', False)
# picker_panels: the vendor and model choosers are the shared picker panel (kilo); composer_panel:
# the composer is a panel with a mode line, '/' popup, '!' shell mode and Tab through the modes.
PICKER = FLAGS.get('picker_panels', False)
COMPOSER = FLAGS.get('composer_panel', False)
BACKDROP = _THEME_JSON.get('backdrop_alpha', 0)


def picker_search_row(query, large=True):
    # The search row of a picker panel as the plain capture shows it: the query from cell 12
    # (large, 88 cells at x 8) or 26 (60 cells at x 22), on a row of its own.
    return b'\n' + b' ' * (12 if large else 26) + query.encode()


# A step marker proving the step by absence instead: the wait ends when every forbidden text is
# gone (the search-row cells share their terminal rows with dimmed history text, so a marker
# anchored to spaces before the query is not reliable once the picker grew more sections).
FILTER_APPLIED = object()


# The noctium popup texts of the vendor and model choosers as the picker panel shows them.
_PICKED = {b'Choose an LLM vendor:': b'Connect a provider', b'OpenRouter*': '\u25cf OpenRouter'.encode(),
           b'Choose a OpenRouter model:': b'Select model', b'openai/gpt-6.1-terra*': '\u25cf openai/gpt-6.1-terra'.encode(),
           b'Search: 6.1-terra': picker_search_row('6.1-terra'), b'Search: luna': picker_search_row('luna')}


def presented(marker):
    # A marker of the literal transcript (noctium: "You:"/"Octium:" labels, tool lines, visible
    # Markdown) as the styled transcript of a message_panels theme shows the same thing; a
    # marker of the vendor and model popups as the picker panel shows it (picker_panels).
    if PICKER and isinstance(marker, bytes) and marker in _PICKED:
        return _PICKED[marker]
    if not PANELS or not isinstance(marker, bytes):
        return marker
    bar = '\u2503  '.encode()
    fixed = {b'You:': bar, b'Octium:': '\u25a3'.encode(), b'```sh': b'echo hello', b'Tool result': bar + b'hello from shell 1',
             b'A **bold** and [link](https://x.test).': b'A bold and link (https://x.test).', b'shared\ntmp': bar + b'shared'}
    if marker in fixed:
        return fixed[marker]
    if marker.startswith(b'Tool call shell'):
        return bar + b'$ '
    m = re.fullmatch(rb'Tool result \[[^\]]+\]: (.*)', marker, re.S)
    if m:
        return bar + m.group(1)
    if marker.count(b'`') == 2:  # inline code: the backticks are markup
        return marker.replace(b'`', b'')
    return marker


if KILO and not PANELS:
    parser.error('--kilo-transcript needs a theme with message panels (--theme kilo)')
if KC and not (PANELS and PICKER and COMPOSER and FLAGS.get('toasts') and FLAGS.get('copy_on_select')):
    parser.error('--kilo-composer needs a theme with message panels, pickers, a composer panel, toasts and '
                 'copy on select (--theme kilo)')
# The noctium captures are references only for the noctium theme.
COMPARE = args.captures.is_dir() and (THEME or 'noctium') == 'noctium'
NO_COMPARE = (f'captures not found at {args.captures}; comparison skipped' if not args.captures.is_dir() else
              f'theme {THEME}: the noctium captures are no reference for it; comparison skipped')


def role_color(role, layer):
    # The SGR color a role paints as decoded by apply_sgr: palette slots as SGR 30-37/90-97
    # (paper 40-47/100-107), RGB as '#rrggbb' (truecolor), Null as the terminal default.
    color = ROLES[role]['color']
    if color is None:
        return 39 if layer == 'fg' else 49
    if color.startswith('slot:'):
        n = int(color[5:])
        return (30 if layer == 'fg' else 40) + n if n < 8 else (90 if layer == 'fg' else 100) + n - 8
    return color


def role_cell(ink, paper):
    # The (fg, bg, bold, italic, underline) a cell painted with these roles carries.
    r = ROLES[ink]
    return (role_color(ink, 'fg'), role_color(paper, 'bg') if paper else 49, r['bold'], r['italic'], r['underline'])
root = Path(tempfile.mkdtemp(prefix='sweagent-tui-replay-'))
# The thread view replay starts in a git repository that both runs share, so the
# detected path (and the linked workspace in the title) is the same in both trees.
repo = root / 'repo'
if args.thread_view or args.noctium_flow or SA:
    repo.mkdir()
    subprocess.run(['git', 'init', '-q', str(repo)], check=True)
# The model ids of noctium's OpenRouter chooser (150536.201, 150620.467), used as the
# fake ~/openrouter-models.txt of the --start-flow and --config replays.
MODELS = [
    'anthropic/claude-haiku-4.5', 'anthropic/claude-sonnet-4.5', 'anthropic/claude-sonnet-4.6',
    'anthropic/claude-opus-4.6', 'anthropic/claude-opus-4.7', 'anthropic/claude-fable-5',
    'anthropic/claude-fable-5.1', 'anthropic/claude-opus-5', 'anthropic/claude-sonnet-5',
    'anthropic/claude-opus-5.5', 'anthropic/claude-sonnet-5.5', 'anthropic/claude-haiku-5.5',
    'anthropic/claude-fable-5.2', 'deepseek/deepseek-r1', 'deepseek/deepseek-v3.2',
    'google/gemini-2.5-flash', 'google/gemini-2.5-flash-lite', 'google/gemini-2.5-pro',
    'google/gemini-3-flash-preview', 'google/gemini-3-pro-preview', 'google/gemini-3.1-flash-lite-preview',
    'google/gemini-3.1-pro-preview', 'google/gemini-3.1-pro-preview-customtools', 'google/gemini-3.5-flash',
    'google/gemini-3.5-flash-lite', 'google/gemini-3.6-flash', 'google/gemini-3.7-flash',
    'google/gemini-3.8-flash', 'google/gemini-4-argon', 'google/gemini-4-carbon', 'google/gemini-4-hydrogen',
    'google/gemini-4-neon', 'meta-llama/llama-3.3-70b-instruct', 'mistralai/codestral-2508',
    'mistralai/mistral-large', 'mistralai/mistral-medium-3.1', 'mistralai/mistral-small-3.2-24b-instruct',
    'moonshotai/kimi-k2-thinking', 'moonshotai/kimi-k2.5', 'openai/gpt-5', 'openai/gpt-5-mini',
    'openai/gpt-5-nano', 'openai/gpt-5.1', 'openai/gpt-5.2', 'openai/gpt-5.2-pro', 'openai/gpt-oss-120b',
    'openai/gpt-5.3-codex', 'openai/gpt-5.3-chat', 'openai/gpt-5.4', 'openai/gpt-5.4-mini',
    'openai/gpt-5.4-nano', 'openai/gpt-5.4-pro', 'openai/gpt-5.5', 'openai/gpt-5.5-pro',
    'openai/gpt-5.6-sol', 'openai/gpt-5.6-terra', 'openai/gpt-5.6-luna', 'openai/gpt-6-astra',
    'openai/gpt-6.1-sol', 'openai/gpt-6.1-terra', 'openai/gpt-6-luna', 'openai/gpt-6.2-astra',
    'openai/gpt-6.2-sol', 'perplexity/sonar', 'perplexity/sonar-pro', 'qwen/qwen3-235b-a22b', 'x-ai/grok-3',
    'x-ai/grok-3-mini', 'x-ai/grok-4',
]
# First-time popups of the thread view, dismissed for the replays that predate them.
THREAD_VIEW_HELP = ['thread-view', 'thread-started', 'running-commands', 'workspace-intro']

NAME_BOX = b'Enter new thread name (ESC to cancel):'
SEARCH_BOX = b'Search threads (case-sensitive, ESC to cancel):'
CONFIG_MENU = (b'LLM config', b'Preferences', b'Security', b'Back')
TV_TIPS = b'This is the thread view:'
TV_TITLE = b'Thread: testi | workspace: (not configured)'
TOKENS1 = b'[tokens:{in:2.23K out:12}]'
tokens2 = b'[tokens:{in:6.70K out:36}]'
answer2 = b"I couldn't run `ls`: tools are not enabled in this build yet."


# Theme-aware color checks of the flow: (step, [(row, text, ink role, paper role)]).
_LIST = [(0, 'Thread#', 'table_header_text', 'table_header_bg'), (53, 'Nav:', 'nav_text', 'nav_bg'),
         (53, '↑', 'nav_key', 'nav_bg')]
_VIEW = [(0, 'Thread: testi', 'header_text', 'header_bg'), (47, 'What can I help with?', 'status_text', 'status_bg'),
         (53, 'Nav:', 'nav_text', 'nav_bg'), (53, 'Ctrl-d', 'nav_key', 'nav_bg')]
FLOW_ROLE_CHECKS = [
    (0, [(24, 'Welcome to SweAgent.', 'popup_text', 'popup_bg'), (23, '┌──', 'popup_border', 'popup_bg')]),
    (1, [(23, 'Connect a provider', 'picker_title', 'picker_bg')] if PICKER else
        [(24, 'Choose an LLM vendor:', 'popup_text', 'popup_bg')]),
    (6, [(27, '*****', 'input_text', 'popup_bg')]),
    (10, _LIST),
    (14, _LIST + [(1, 'testi', 'table_cursor_text', 'table_cursor_bg')]),
    (16, _VIEW),
    (17, _VIEW + [(49, 'hello world!', 'composer_text', 'composer_bg') if COMPOSER else
                  (48, 'hello world!', 'composer_text', None)]),
    (20, _VIEW + ([(2, '\u2503', 'user_bar', 'transcript_bg'), (2, 'hello world!', 'text', 'panel_bg'),
                   (5, 'Hello world! How can I help?', 'text', 'transcript_bg'), (7, '\u25a3', 'footer_mode', 'transcript_bg')]
                  if PANELS else
                  [(1, 'You:', 'user_label', None), (2, 'hello world!', 'text', None),
                   (4, 'Octium:', 'assistant_label', None), (5, 'Hello world! How can I help?', 'assistant_text', None)])),
    (29, _LIST + [(1, 'testi', 'table_cursor_text', 'table_cursor_bg')]),
    (61, _LIST + [(1, 'testi', 'table_cursor_text', 'table_cursor_bg')]),
]


_DIALOGUE = ('tool answer', 'history focus', 'workspace intro', 'workspace chooser')


def flow_reason(screen, row):
    # Why a row of the flow differs from its noctium capture: 'deliberate: ...' (a SweAgent
    # choice), 'reference: ...' (the capture shows another moment), 'gap: ...' (a known
    # difference still open); None: unexplained, which fails the replay.
    y, state, ours, theirs = row[:4]
    if y == HEIGHT - 1:
        # The footer ends with the program name; noctium's version text is longer (and clipped).
        mine = ours.removesuffix('SweAgent').rstrip()
        cut = theirs.find(' octium-v0')
        if mine == (theirs[:cut] if cut >= 0 else theirs).rstrip():
            return 'deliberate: SweAgent name in the footer'
        if screen in _DIALOGUE:
            return 'reference: other dialogue (token totals)'
        if screen == 'thinking':
            return "reference: the capture is the second turn's Thinking (the first turn's was not captured)"
        return None
    if screen == 'welcome':
        return 'deliberate: SweAgent name (the box is two cells wider)'
    if screen == 'vendor':
        return "deliberate: SweAgent's default vendor OpenRouter has the * (noctium's current vendor: OpenAI)"
    if screen == 'key typed':
        return 'deliberate: masked key (noctium echoes it; the capture is redacted)'
    if screen == 'thinking':
        return "reference: the capture is the second turn's Thinking (the first turn's was not captured)"
    if y == 1 and theirs.startswith('│        1 │     idle │') and ours.startswith('│        1 │     idle │'):
        return 'deliberate: times from the fake clock'
    if 'Reasoning effort (low/medium/high) [default]' in ours:
        return "deliberate: SweAgent's default effort ([default]) before Medium is picked"
    if 'Require approvals for running shell commands [on]' in ours:
        return "deliberate: SweAgent's default (approvals on) before the toggle"
    if screen == 'running commands':
        if y in (9, 10):
            return 'deliberate: SweAgent shows the tool call in the history'
        if 23 <= y <= 30:
            return 'deliberate: no sandbox texts'
        if y == 47 and re.sub(r'\d+s', 'Ns', ours) == re.sub(r'\d+s', 'Ns', theirs):
            return 'deliberate: fake clock (the fake provider answers at once)'
    if screen in _DIALOGUE:
        if screen == 'workspace intro' and 23 <= y <= 30 and y != 21:
            return 'deliberate: no clone, no sandbox texts'
        if screen == 'workspace chooser' and y == 24:
            return "reference: the replay's repository path"
        if y < 47:
            return ("reference: other dialogue (noctium's sandbox runner was missing, 145834.280, and a third "
                    "exchange followed, 150046.825); SweAgent also shows the tool call and result")
    return None



def screen_diffs(ours, capture):
    # Per row of a whole screen: (row, 'match' | 'text-diff' | 'color-diff', our text,
    # noctium text, first differing column).
    mine = screen_cells(ours.decode('utf-8'))
    theirs = screen_cells(capture.read_text(encoding='utf-8', errors='replace'))
    out = []
    for y in range(HEIGHT):
        a = mine[y] if y < len(mine) else []
        b = theirs[y] if y < len(theirs) else []
        a = (a + [(' ', 39, 49)] * WIDTH)[:WIDTH]; b = (b + [(' ', 39, 49)] * WIDTH)[:WIDTH]
        ta, tb = ''.join(x[0] for x in a), ''.join(x[0] for x in b)
        if ta != tb:
            out.append((y, 'text-diff', ta.rstrip(), tb.rstrip(), next(x for x in range(WIDTH) if a[x][0] != b[x][0])))
        elif a != b:
            x = next(x for x in range(WIDTH) if a[x] != b[x])
            out.append((y, 'color-diff', ta.rstrip(), tb.rstrip(), x, a[x][1:], b[x][1:]))
        else:
            out.append((y, 'match', ta.rstrip(), tb.rstrip(), None))
    return out


def thread_view_steps(run_text):
    # The thread view walk shared by --thread-view and --noctium-flow: from the empty
    # list through the first answer to the "Running commands:" popup of a tool call.
    run = run_text.encode() if isinstance(run_text, str) else run_text
    return [
        (None, b'Quit:ESC', (b'Thread#',), ()),
        ('n', NAME_BOX, (), ()),
        ('TEXT:testi', NAME_BOX, (b'testi',), ()),
        ('Enter', b"You've made your first thread.", (), (), 'testi'),
        ('Enter', b'Archive:a', (('idle', 'testi'),), (b"You've made",), 'testi'),
        # +5: open the thread: title bar and the tips popup.
        ('Enter', TV_TIPS, (TV_TITLE, b'What can I help with?', b'FocusHistory:ESC'), (b'Thread#',)),
        # +6: OK: the empty thread view.
        ('Enter', b'FocusHistory:ESC', (TV_TITLE, b'What can I help with?'), (TV_TIPS, b'tokens')),
        ('TEXT:hello world!', b'hello world!', (b'What can I help with?',), ()),
        # +8: Ctrl-D sends; the text stays in the input pane while the popup shows.
        ('C-d', b'Thread started.', (b'hello world!',), ()),
        # +9: OK: the held fake provider is thinking.
        ('Enter', b'Thinking(0s)...', (b'You:', b'hello world!', b'[time:0s req:1 tools:0]'), (b'Thread started.',)),
        # +10: F6 releases the fake provider: the answer and the token counter.
        ('F6', TOKENS1, (b'Octium:', b'Hello world! How can I help?', b'What can I help with?'), (b'Thinking',)),
        ('TEXT:' + run.decode(), run, (), ()),
        # +12: the tool call shows the first-time "Running commands:" popup.
        ('C-d', b'Running commands:', (b'without a sandbox',), (b'Thread started.',)),
    ]


def config_walk(state):
    # The configuration walk shared by --config and --noctium-flow (from the thread
    # list with the one thread testi in `state`): LLM config, the model chooser with
    # search, Preferences, Security, back to the list.
    prefs = b'Preferences:'
    menu = CONFIG_MENU
    # The model chooser as a picker starts on the current model (kilo 151718.272) instead of the
    # first row, so its Up steps stay within the list; the walk picks the same model.
    chooser = [
        ('Enter', b'Choose a OpenRouter model:', (b'openai/gpt-6.1-terra*', b'openai/gpt-5.3-chat'), (b'x-ai/grok-4',)),
        ('Up', b'Choose a OpenRouter model:', (b'openai/gpt-6.1-terra', b'openai/gpt-6.1-sol'), ()),
        ('Up', b'Choose a OpenRouter model:', (), ()),
    ] if PICKER else [
        ('Enter', b'Choose a OpenRouter model:', (b'anthropic/claude-haiku-4.5', b'openai/gpt-5.3-chat'), (b'x-ai/grok-4',)),
        ('Up', b'x-ai/grok-4', (b'openai/gpt-6.1-terra*', b'google/gemini-3.1-pro-preview'), (b'anthropic/',)),
        ('Up', b'x-ai/grok-4', (), ()),
    ]
    return [
        # +0: c: Configuration; Enter: LLM config with the current values.
        ('c', b'Configuration:', menu, ()),
        ('Enter', b'LLM config:', (b'Vendor [openrouter]', b'Model [openai/gpt-6.1-terra]', b'API key [set]'), ()),
        ('Down', b'LLM config:', (), ()),
        # +3: the tall model chooser; Up wraps to the end of the list.
    ] + chooser + [
        # +6: type-to-search: "luna" leaves the two luna models.
        ('TEXT:luna', b'Search: luna', (b'openai/gpt-5.6-luna', b'openai/gpt-6-luna'), (b'x-ai/grok-4', b'terra')),
        ('Down', b'Search: luna', (), ()),
        ('Enter', b'Model [openai/gpt-6-luna]', (b'Vendor [openrouter]',), (b'Choose a',)),
        ('Up', b'Model [openai/gpt-6-luna]', (), ()),
        ('Enter', b'Configuration:', menu, (b'LLM config:',)),
        ('Down', b'Configuration:', (), ()),
        # +12: Preferences, the yes/no question (No is the current value) and the effort popup.
        ('Enter', prefs, (b'Reasoning effort (low/medium/high) [default]', b'Text wrapping in frames [word]'), ()),
        ('Enter', b'Summarize dialogue when continuing threads?', (b'Yes', b'No'), (prefs,)),
        ('Enter', prefs, (b'Summarize dialogue when continuing threads [off]',), (b'Yes',)),
        ('Down', prefs, (), ()),
        ('Enter', b'Reasoning effort:', (b'Low', b'Medium (default)', b'High'), (prefs,)),
        ('Down', b'Reasoning effort:', (), ()),
        ('Enter', b'Reasoning effort (low/medium/high) [medium]', (), (b'Reasoning effort:',)),
        ('Up', prefs, (), ()),
        ('Enter', b'Configuration:', menu, (prefs,)),
        ('Down', b'Configuration:', (), ()),
        ('Down', b'Configuration:', (), ()),
        # +23: Security; Enter toggles the approvals row (SweAgent's default: on).
        ('Enter', b'Security:', (b'Require approvals for running shell commands [on]',
                                 b'Enable audit logging (logs prompts/tool use) [on]'), ()),
        ('Enter', b'Require approvals for running shell commands [off]', (), ()),
        ('Up', b'Security:', (), ()),
        ('Enter', b'Configuration:', menu, (b'Security:',)),
        ('Up', b'Configuration:', (), ()),
        ('Enter', b'Quit:ESC', ((state, 'testi'),), (b'Configuration:',), 'testi'),
    ]


# The config walk's capture cases: (name, step from the walk start, capture, rows, strict rows, columns).
_MENU_ROWS, _CHOOSER_ROWS, _PREFS_ROWS = range(23, 31), range(2, 53), range(21, 33)
_NOT25 = [y for y in _PREFS_ROWS if y != 25]
CONFIG_CASES = [
    ('configuration', 0, '150456.958', _MENU_ROWS, _MENU_ROWS, None),
    ('llm config', 1, '150514.968', _MENU_ROWS, _MENU_ROWS, None),
    ('model chooser', 3, '150536.201', _CHOOSER_ROWS, _CHOOSER_ROWS, None),
    ('model chooser top border', 3, '150536.201', (1,), (), range(30, 73)),
    ('model chooser wrapped to the end', 4, '150620.467', _CHOOSER_ROWS, _CHOOSER_ROWS, None),
    ('model chooser up', 5, '150621.514', _CHOOSER_ROWS, _CHOOSER_ROWS, None),
    ('llm config new model', 8, '150622.579', _MENU_ROWS, _MENU_ROWS, None),
    ('configuration after back', 10, '150645.784', _MENU_ROWS, _MENU_ROWS, None),
    ('configuration preferences focused', 11, '150646.312', _MENU_ROWS, _MENU_ROWS, None),
    ('preferences', 12, '150656.116', _PREFS_ROWS, _NOT25, None),
    ('summarize question', 13, '150741.436', range(2, 52), range(2, 52), None),
    ('preferences after no', 14, '150759.887', _PREFS_ROWS, _NOT25, None),
    ('preferences effort focused', 15, '150806.566', _PREFS_ROWS, _NOT25, None),
    ('effort popup', 16, '150807.093', range(23, 30), range(23, 30), None),
    ('effort medium focused', 17, '150837.344', range(23, 30), range(23, 30), None),
    ('preferences after medium', 18, '150838.380', _PREFS_ROWS, _PREFS_ROWS, None),
    ('preferences back focused', 19, '150841.464', _PREFS_ROWS, _PREFS_ROWS, None),
    ('configuration from preferences', 20, '150841.985', _MENU_ROWS, _MENU_ROWS, None),
    ('configuration preferences', 21, '150842.506', _MENU_ROWS, _MENU_ROWS, None),
    ('configuration security focused', 22, '150843.028', _MENU_ROWS, _MENU_ROWS, None),
    ('security default', 23, '150843.549', range(23, 30), (23, 24, 25, 27, 28, 29), None),
    ('security approvals off', 24, '150843.549', range(23, 30), range(23, 30), None)]


# --noctium-flow: (name, flow step, noctium capture) for every state with a capture.
FLOW_CAPTURES = [
    ('welcome', 0, '143653.173'), ('vendor', 1, '143803.339'), ('key prompt', 5, '144644.039'),
    ('key typed', 6, '144914.574'), ('help', 9, '144951.240'), ('empty list', 10, '145318.288'),
    ('name popup', 11, '145420.887'), ('name typed', 12, '145436.901'), ('first-thread tips', 13, '145447.208'),
    ('one thread', 14, '145524.576'), ('thread view tips', 15, '145557.806'), ('empty thread view', 16, '145627.197'),
    ('typed input', 17, '145636.530'), ('thread started', 18, '145706.421'), ('thinking', 19, '145801.195'),
    ('answer', 20, '145725.685'), ('run typed', 21, '145752.410'), ('running commands', 22, '145803.858'),
    ('tool answer', 24, '145834.280'), ('history focus', 25, '150238.459'), ('workspace intro', 26, '150241.036'),
    ('workspace chooser', 27, '150329.890'), ('list after thread', 29, '150412.713'),
] + [(name, 30 + step, stamp) for name, step, stamp, *_ in CONFIG_CASES if name != 'model chooser top border'] + [
    ('search popup', 59, '150917.890'), ('search typed', 60, '150920.473'), ('search result', 61, '150948.171'),
    ('search left', 62, '151006.640'),
]


def navigation_cells(ansi, row):
    # (char, fg, bg) cells of one row of a whole capture (the SGR state carries across rows).
    return screen_cells(ansi.decode('utf-8'))[row]


def expected_navigation_prefix(width):
    # From the matched Noctium focus-history capture; truncate at pane edge. The colors
    # are the theme's nav_text, nav_key and nav_bg roles (noctium: SGR 30, 31 and 46).
    text, key, paper = role_color('nav_text', 'fg'), role_color('nav_key', 'fg'), role_color('nav_bg', 'bg')
    segments = [('Nav:', text), ('↑', key), ('/', text), ('↓', key), ('/', text),
                ('→', key), ('/', text), ('←', key), ('/', text), ('PgUp', key),
                ('/', text), ('PgDn', key), ('/', text), ('Home', key), ('/', text),
                ('End', key), (' Send:', text), ('Ctrl-d', key)]
    return [(c, fg, paper) for value, fg in segments for c in value][:width]


def apply_sgr(seq, fg, bg):
    # One SGR sequence; 38/48;2;r;g;b and 38/48;5;n are one color each ('#rrggbb', 'c<n>').
    values = [int(x or '0') for x in seq[2:-1].split(';')]
    i = 0
    while i < len(values):
        value = values[i]; i += 1
        if value in (38, 48) and i < len(values):
            if values[i] == 2:
                color = '#%02x%02x%02x' % tuple(values[i + 1:i + 4]); i += 4
            else:
                color = 'c%d' % values[i + 1]; i += 2
            if value == 38: fg = color
            else: bg = color
        elif value == 0: fg, bg = 39, 49
        elif 30 <= value <= 39 or 90 <= value <= 97: fg = value
        elif 40 <= value <= 49 or 100 <= value <= 107: bg = value
    return fg, bg


def sgr_cells(ansi_row):
    # (char, fg, bg) per cell from one tmux 'capture-pane -e' row; tabs expand to 8.
    fg, bg, cells = 39, 49, []
    for part in re.split(r'(\x1b\[[0-9;]*m)', ansi_row):
        if part.startswith('\x1b['):
            fg, bg = apply_sgr(part, fg, bg)
        else:
            for c in part:
                if c == '\t':
                    cells.extend((' ', fg, bg) for _ in range(8 - len(cells) % 8))
                else:
                    cells.append((c, fg, bg))
    return cells


def screen_cells(ansi):
    # (char, fg, bg) rows of a whole 'capture-pane -e' screen. tmux does not
    # repeat the SGR state at the start of a row, so it carries across rows.
    fg, bg, rows = 39, 49, []
    for row in ansi.split('\n'):
        # A trailing tab (tmux artifact in some noctium captures, see 150241.036) is
        # trimmed blank cells, like the trailing spaces tmux drops.
        row = re.sub(r'[ \t]*\t$', '', row)
        cells = []
        for part in re.split(r'(\x1b\[[0-9;]*m)', row):
            if part.startswith('\x1b['):
                fg, bg = apply_sgr(part, fg, bg)
            else:
                for c in part:
                    if c == '\t':
                        cells.extend((' ', fg, bg) for _ in range(8 - len(cells) % 8))
                    else:
                        cells.append((c, fg, bg))
        rows.append(cells)
    return rows


def styled_cells(ansi):
    # (char, fg, bg, bold, italic, underline) rows of a whole capture; the SGR state
    # carries across rows as in screen_cells.
    fg, bg, bold, italic, underline, rows = 39, 49, False, False, False, []
    for row in ansi.split('\n'):
        row = re.sub(r'[ \t]*\t$', '', row)
        cells = []
        for part in re.split(r'(\x1b\[[0-9;]*m)', row):
            if part.startswith('\x1b['):
                fg, bg = apply_sgr(part, fg, bg)
                values = [int(x or '0') for x in part[2:-1].split(';')]
                i = 0
                while i < len(values):
                    v = values[i]; i += 1
                    if v in (38, 48) and i < len(values):
                        i += 4 if values[i] == 2 else 2
                    elif v == 0: bold = italic = underline = False
                    elif v == 1: bold = True
                    elif v == 3: italic = True
                    elif v == 4: underline = True
                    elif v == 22: bold = False
                    elif v == 23: italic = False
                    elif v == 24: underline = False
            else:
                for c in part:
                    if c == '\t':
                        cells.extend((' ', fg, bg, bold, italic, underline) for _ in range(8 - len(cells) % 8))
                    else:
                        cells.append((c, fg, bg, bold, italic, underline))
        rows.append(cells)
    return rows


def check_roles(name, ansi, checks):
    # Theme-aware color checks: each (row, text, ink role, paper role) says that the
    # first occurrence of `text` on that row (None: the row's first cell) is painted
    # with the roles' colors and attributes. Returns report lines and failures.
    rows = styled_cells(ansi.decode('utf-8'))
    report, failed = [], []
    for y, text, ink, paper in checks:
        line = ''.join(c[0] for c in rows[y]) if y < len(rows) else ''
        at = 0 if text is None else line.find(text)
        if at < 0:
            failed.append(f'{name}: row {y} has no {text!r}'); continue
        span = rows[y][at:at + (1 if text is None else len(text))]
        want = role_cell(ink, paper)
        bad = [c for c in span if c[0] != ' ' and c[1:] != want]
        state = 'match' if not bad else 'differs'
        report.append(f'{name} row {y} {text or "first cell"!r}: {ink}/{paper or "-"} {state}' +
                      (f' (want {want}, got {bad[0][1:]})' if bad else ''))
        if bad: failed.append(report[-1])
    return report, failed


def dimmed(color):
    # A '#rrggbb' color under black at BACKDROP alpha, rounded as DimColor in Picker.cpp.
    if BACKDROP <= 0 or not isinstance(color, str) or not color.startswith('#'):
        return color
    keep = 255 - BACKDROP
    return '#' + ''.join('%02x' % ((int(color[i:i + 2], 16) * keep + 127) // 255) for i in (1, 3, 5))


def foreign_colors(result, skip=()):
    # Colors on any captured screen that no theme role gives (in either layer); `skip`: file names left out.
    allowed = {39, 49}
    for role in ROLES:
        allowed |= {role_color(role, 'fg'), role_color(role, 'bg')}
    # Behind a picker panel the screen is dimmed: black at the theme's backdrop_alpha over a role.
    allowed |= {dimmed(c) for c in list(allowed)}
    found = {}
    for path in sorted(result.glob('*.ansi')):
        if path.name in skip:
            continue
        for row in styled_cells(path.read_text(encoding='utf-8')):
            for cell in row:
                for color in cell[1:3]:
                    if color not in allowed:
                        found.setdefault(color, path.name)
    return found


def compare_with_capture(name, ours, capture, rows, strict_rows, columns=None, carry=False):
    # Per-cell text and SGR colors of some rows against a noctium capture.
    # `columns` limits the comparison (for example the footer without its
    # right-aligned version text); `carry` decodes the SGR state across rows.
    theirs_text = capture.read_text(encoding='utf-8', errors='replace')
    mine_text = ours.decode('utf-8')
    if carry:
        theirs, mine = screen_cells(theirs_text), screen_cells(mine_text)
    else:
        theirs = [sgr_cells(r) for r in theirs_text.split('\n')]
        mine = [sgr_cells(r) for r in mine_text.split('\n')]
    span = columns or range(WIDTH)
    report, failed = [], []
    for y in rows:
        a = mine[y] if y < len(mine) else []
        b = theirs[y] if y < len(theirs) else []
        a = a + [(' ', 39, 49)] * (WIDTH - len(a)); b = b + [(' ', 39, 49)] * (WIDTH - len(b))
        a = [a[x] for x in span]; b = [b[x] for x in span]
        text = ''.join(c for c, _, _ in a) == ''.join(c for c, _, _ in b)
        color = [x[1:] for x in a] == [x[1:] for x in b]
        state = 'match' if text and color else ('text-diff' if not text else 'color-diff')
        where = f' cols {span[0]}-{span[-1]}' if columns else ''
        report.append(f'{name} row {y}{where}: {state}')
        if state != 'match':
            report.append('  ours:    ' + ''.join(c for c, _, _ in a).rstrip())
            report.append('  noctium: ' + ''.join(c for c, _, _ in b).rstrip())
            if not text:
                diff = [x for x in range(len(a)) if a[x][0] != b[x][0]]
                report.append(f'  text differs in {len(diff)} cells, first at col {span[diff[0]]}')
            if not color:
                diff = [x for x in range(len(a)) if a[x][1:] != b[x][1:]]
                report.append(f'  colors differ in {len(diff)} cells, first at col {span[diff[0]]}: '
                              f'ours fg/bg {a[diff[0]][1]}/{a[diff[0]][2]}, noctium {b[diff[0]][1]}/{b[diff[0]][2]}')
            if y in strict_rows: failed.append(y)
    return report, failed


def row_has(screen, state, name):
    # The thread row whose Name cell is `name` shows `state` in the State column.
    for line in screen.decode('utf-8').split('\n'):
        if line.rstrip().endswith('│ ' + name):
            return f'│ {state:>8} │' in line
    return False


def selected_name(ansi):
    # Name of the thread row painted with the theme's cursor paper (noctium: SGR 46).
    paper = role_color('table_cursor_bg', 'bg')
    for cells in screen_cells(ansi.decode('utf-8'))[1:HEIGHT - 1]:
        text = ''.join(c for c, _, _ in cells)
        at = text.rfind('│ ')
        if at >= 0 and text.startswith('│') and len(cells) > at + 2 and cells[at + 2][2] == paper:
            return text[at + 2:].rstrip()
    return None


def tmux(sock, *args):
    return subprocess.check_output(['tmux', '-L', sock, *args], stderr=subprocess.PIPE)


def wait_state(sock, dump, marker, selected=None, avoid=()):
    deadline = time.monotonic() + 15
    last = None
    stable = 0
    stem = binary.stem
    while time.monotonic() < deadline:
        screen = tmux(sock, 'capture-pane', '-t', 'probe', '-p')
        ansi = tmux(sock, 'capture-pane', '-t', 'probe', '-p', '-e')
        try:
            text = (dump / (stem + '_latest.txt')).read_bytes()
            attrs = (dump / (stem + '_latest.attrs')).read_bytes()
        except FileNotFoundError:
            time.sleep(.1)
            continue
        state = (screen, ansi, text, attrs)
        if ((marker is None or (marker in screen and marker in text)) and state == last and
                not any(a in screen for a in avoid) and
                (selected is None or selected_name(ansi) == selected)):
            stable += 1
            if stable >= 3:
                return state
        else:
            stable = 0
        last = state
        time.sleep(.1)
    visible = last[0].decode(errors='replace') if last else '<no capture>'
    raise RuntimeError(f'timed out waiting for {marker!r} (selected {selected!r}); last pane: {visible!r}')



# ---- --kilo-transcript: role checks, capture comparison, exit summary ----

KILO_CAPTURE = lambda stamp: args.captures / f'kilo-20261219-{stamp}.ansi'


def scanner_frame(tick, n=8):
    # The scanner as Transcript.cpp ScannerFrame draws it: (glyph, style) per cell;
    # style 0 idle, 1 head, 2..5 the tail.
    period = 2 * (n - 1)
    p = tick % period
    head = p if p < n else period - p
    direction = 1 if p < n else -1
    cells = [('\u2b1d', 0)] * n
    cells[head] = ('\u25a0', 1)
    for k in range(1, 5):
        at = head - direction * k
        if 0 <= at < n:
            cells[at] = ('\u25a0', 1 + k)
    return cells


SCANNER_ROLES = ['scanner_idle', 'scanner_head', 'scanner_tail1', 'scanner_tail2', 'scanner_tail3', 'scanner_tail4']


def find_text(rows, text, nth=0, start=None):
    # (y, x) of the nth row that contains text (rows: styled_cells); start: the row text begins so.
    seen = 0
    for y, row in enumerate(rows):
        line = ''.join(c[0] for c in row)
        x = line.find(text)
        if x >= 0 and (start is None or line.startswith(start)):
            if seen == nth:
                return y, x
            seen += 1
    return None


def cell_style(cell):
    return cell[1:]


def kilo_checks(result, steps, root, click_at):
    failures, report = [], []
    status_row = HEIGHT - 7
    # 1. The scanner: three consecutive frames in the hint row (cells 3..10), colors from roles.
    ticks = []
    for step in (6, 7, 8):
        rows = styled_cells((result / f'step{step}.ansi').read_text(encoding='utf-8'))
        cells = rows[status_row][3:11]
        line = ''.join(c[0] for c in rows[status_row])
        if line[13:25] != 'F6 interrupt':
            failures.append(f'step{step}: "F6 interrupt" is not at col 13 of the hint row: {line!r}')
        match = None
        for tick in range(14):
            frame = scanner_frame(tick)
            if all(c[0] == g for c, (g, _) in zip(cells, frame)) and all(
                    c[1] == role_color(SCANNER_ROLES[st], 'fg') for c, (_, st) in zip(cells, frame)):
                match = tick
                break
        if match is None:
            failures.append(f'step{step}: scanner cells {"".join(c[0] for c in cells)!r} are no frame with role colors')
        ticks.append(match)
        report.append(f'scanner step{step}: {"".join(c[0] for c in cells)} frame {match} '
                      f'(fg {", ".join(str(c[1]) for c in cells)})')
    if None not in ticks and [(t - ticks[0]) % 14 for t in ticks] != [0, 1, 2]:
        failures.append(f'scanner frames do not advance one step per key: {ticks}')
    final = styled_cells((result / 'step12.ansi').read_text(encoding='utf-8'))
    if any(c[0] in '\u25a0\u2b1d' for c in final[status_row]):
        failures.append('the scanner is still drawn after the turn ended')
    # 2. The styled transcript: every element in its role (ink, paper) as --dump-theme gives them.
    rows = final
    paper = 'transcript_bg'
    checks = [('Hello, world!', 'md_heading', paper, 0, None), ('bold', 'md_bold', paper, 0, None),
              ('italic', 'md_italic', paper, 0, None), ('inline code', 'md_code', paper, 0, None),
              ('- ', 'md_list_marker', paper, 0, '     - First'), ('First item', 'text', paper, 0, None),
              ('\u2502', 'md_quote_bar', paper, 0, '     \u2502 A'), ('A quoted line for emphasis.', 'md_quote_text', paper, 0, None),
              ('ls -l', 'code_text', paper, 0, None), ('Avaa demo', 'md_link_text', paper, 0, '     See'),
              ('(https://example.com/demo)', 'md_link_url', paper, 0, '     See'),
              ('\u250c', 'md_table_border', paper, 0, None), ('Nimi', 'md_table_header', paper, 0, None),
              ('Valmis', 'text', paper, 0, None),
              ('---', 'diff_marker', 'diff_del_bg', 0, '     --- demo'), ('+++', 'diff_marker', 'diff_add_bg', 0, '     +++'),
              ('-', 'diff_marker', 'diff_del_bg', 0, '     -status'), ('status: draft', 'diff_del_text', 'diff_del_bg', 0, None),
              ('+', 'diff_marker', 'diff_add_bg', 0, '     +status'), ('status: ready', 'diff_add_text', 'diff_add_bg', 0, None),
              ('- Thought: 6m 0s', 'thought_open', paper, 0, None),
              ('Planning a short Markdown sample', 'thought_text', paper, 0, None),
              ('\u2503', 'user_bar', 'transcript_bg', 0, None), ('please show some markdown styling', 'text', 'panel_bg', 0, None),
              ('\u25a3', 'footer_mode', paper, 0, None)]
    for text, ink, pap, nth, start in checks:
        at = find_text(rows, text, nth, start)
        if at is None:
            failures.append(f'step12 has no {text!r}'); continue
        y, x = at
        want = role_cell(ink, pap)
        bad = [c for c in rows[y][x:x + len(text)] if c[0] != ' ' and cell_style(c) != want]
        report.append(f'role step12 row {y} col {x} {text!r}: {ink}/{pap} ' + ('match' if not bad else f'differs (want {want}, got {cell_style(bad[0])})'))
        if bad: failures.append(report[-1])
    # The markup characters never reach the screen.
    text12 = (result / 'step12.txt').read_text()
    for markup in ('**', '```', '# Hello', '|---', '](https'):
        if markup in text12:
            failures.append(f'markup {markup!r} visible in step12')
    # 3. Tool block: 10 of 14 lines, then … and Click to expand; open: all 14 and Click to collapse.
    closed = (result / 'step15.txt').read_text().splitlines()
    opened = (result / 'step16.txt').read_text().splitlines()
    # (the scrollbar column is cut off first)
    numbers = lambda lines: [l[:WIDTH - 2].strip()[1:].strip() for l in lines if re.fullmatch(r'\s*\u2503\s+\d+\s*', l[:WIDTH - 2])]
    if numbers(closed) != [str(i) for i in range(1, 11)] or numbers(opened) != [str(i) for i in range(1, 15)]:
        failures.append(f'tool block lines: closed {numbers(closed)}, open {numbers(opened)}')
    if numbers((result / 'step17.txt').read_text().splitlines()) != [str(i) for i in range(1, 11)]:
        failures.append('e did not close the tool block')
    report.append(f'tool block: click at cell {click_at}; closed 10 lines + \u2026 + Click to expand; open 14 lines + Click to collapse')
    (result / 'kilo-checks.txt').write_text('\n'.join(report) + '\n')
    compare = kilo_capture_compare(result)
    (result / 'capture-compare.txt').write_text(compare)
    if failures:
        raise RuntimeError('kilo transcript: ' + '; '.join(failures[:12]) + f'; artifacts: {root}')


def compare_rows(name, ours, theirs, oy, ty, count, reasons, columns=None):
    # Rows oy.. of ours against ty.. of the capture, cell by cell (text, fg, bg, bold, italic,
    # underline). reasons(text_equal, row_index) explains a difference.
    lines, same = [], 0
    span = columns or range(WIDTH - 2)
    blank = (' ', 39, 49, False, False, False)
    for k in range(count):
        a = ours[oy + k] if 0 <= oy + k < len(ours) else []
        b = theirs[ty + k] if 0 <= ty + k < len(theirs) else []
        # tmux drops a row's trailing blank cells; a padded cell's paper is unknown, so where
        # one screen's row ended, only the text is compared (the app's .attrs dump has the paper).
        ends = min(len(a), len(b))
        a = a + [blank] * (WIDTH - len(a)); b = b + [blank] * (WIDTH - len(b))
        a = [a[x] for x in span]; b = [b[x] for x in span]
        ta, tb = ''.join(c[0] for c in a), ''.join(c[0] for c in b)
        # A blank cell's ink is invisible: compare only its paper.
        style = lambda c: (c[2],) if c[0] == ' ' else c[1:]
        # Styles are compared where both screens show the same character.
        sdiff = [span[x] for x in range(len(a)) if a[x][0] == b[x][0] and style(a[x]) != style(b[x])
                 and (span[x] < ends or a[x][0] != ' ')]
        if ta == tb and not sdiff:
            same += 1
            lines.append(f'  row {oy + k} ~ kilo {ty + k}: match')
            continue
        kind = 'style-diff' if ta == tb else 'text-diff'
        why = reasons(ta == tb, k)
        lines.append(f'  row {oy + k} ~ kilo {ty + k}: {kind}: {why}')
        lines.append('    ours: ' + ta.rstrip())
        lines.append('    kilo: ' + tb.rstrip())
        if sdiff:
            x = sdiff[0]
            ca, cb = a[span.index(x)], b[span.index(x)]
            lines.append(f'    styles differ in {len(sdiff)} cells, first col {x}: ours {ca[1:]} kilo {cb[1:]}')
    return [f'{name}: {same}/{count} rows match cell by cell'] + lines, same, count


def kilo_capture_compare(result):
    out = [f'# --kilo-transcript --theme {THEME}: our screens against the kilo captures ({WIDTH}x{HEIGHT})', '',
           'Cell by cell: text, fg, bg, bold, italic, underline (blank cells: paper only), columns 0-101',
           '(kilo leaves its two rightmost columns to the scrollbar). Each block is anchored at a text',
           'row in both screens, as kilo anchors the conversation at the bottom and we at the top.', '']
    if not args.captures.is_dir():
        return '\n'.join(out + [f'captures not found at {args.captures}; comparison skipped']) + '\n'
    total = [0, 0]
    ours = lambda step: styled_cells((result / f'step{step}.ansi').read_text(encoding='utf-8'))
    cap = lambda stamp: styled_cells(KILO_CAPTURE(stamp).read_text(encoding='utf-8', errors='replace'))
    def block(name, step, stamp, our_anchor, cap_anchor, count, reasons, our_start=None, cap_start=None,
              our_off=0, cap_off=0, columns=None):
        if not KILO_CAPTURE(stamp).exists():
            out.append(f'{name}: capture {stamp} missing'); return
        a, b = ours(step), cap(stamp)
        pa, pb = find_text(a, our_anchor, 0, our_start), find_text(b, cap_anchor, 0, cap_start)
        if pa is None or pb is None:
            out.append(f'{name}: anchor not found (ours {pa}, kilo {pb})'); return
        lines, same, n = compare_rows(f'{name} (step{step} vs {stamp})', a, b, pa[0] + our_off, pb[0] + cap_off,
                                      count, reasons, columns)
        out.extend(lines); total[0] += same; total[1] += n
    fake = lambda text: lambda eq, k: ('fake data: ' + text) if not eq else 'UNEXPLAINED style difference'
    block('user panel', 12, '152353.762', 'please show some markdown styling', 'please show some markdown styling', 2,
          lambda eq, k: 'UNEXPLAINED', our_off=-1, cap_off=-1)
    block('message time', 12, '155405.648', '\u2503  ', '3:53 PM', 1,
          lambda eq, k: 'fake clock: our message time is the fake clock\'s' if not eq else 'UNEXPLAINED',
          our_start='  \u2503  ', cap_start='  \u2503  3:53', our_off=2)
    block('heading', 12, '152353.762', 'Hello, world!', 'Hello, world!', 1, lambda eq, k: 'UNEXPLAINED')
    block('inline styles', 12, '152353.762', 'some', 'some', 1, our_start='     Here', cap_start='     Here',
          reasons=
          lambda eq, k: "the capture's model wrote a typographic apostrophe (\u2019); the fake answer has an ASCII one (')"
          if not eq else 'UNEXPLAINED')
    block('list', 12, '152353.762', '- First item', '- First item', 2, lambda eq, k: 'UNEXPLAINED')
    block('quote', 12, '152353.762', 'A quoted line', 'A quoted line', 1, lambda eq, k: 'UNEXPLAINED')
    block('footer', 12, '152353.762', '\u25a3', '\u25a3', 1,
          lambda eq, k: ("fake session: the agent mode (Code) as kilo, but the model id where kilo shows its model name; the duration is the fake clock's"
                         if COMPOSER else "fake session: SweAgent's approval mode (Yolo) and model id where kilo shows its agent mode (Code) and model name; the duration is the fake clock's"),
          cap_start='     \u25a3  Code \u00b7 GPT-6 Luna \u00b7 1.9s')
    block('table', 12, '155405.648', '\u250c', '\u250c', 5, lambda eq, k: 'UNEXPLAINED')
    block('diff', 12, '155243.000', '--- demo-before', '--- demo-before', 6, lambda eq, k: 'UNEXPLAINED',
          our_start='     ---', cap_start='     ---')
    block('thought (open)', 12, '153628.748', '- Thought:', '- Thought:', 3,
          lambda eq, k: 'fake data: the duration and reasoning text differ' if not eq else 'UNEXPLAINED')
    block('tool block (closed) top', 15, '152441.081', '$ seq 1 14', '$ ls', 4,
          lambda eq, k: 'fake data: our command seq 1 14 prints 1..14 where kilo ran ls' if not eq else
          'kilo paints the command in #ffffff, ours in the text role',
          our_off=-1, cap_off=-1)
    block('tool block (closed) cut', 15, '152441.081', '\u2026', '\u2026', 4, lambda eq, k: 'UNEXPLAINED',
          our_start='  \u2503  \u2026', cap_start='  \u2503  \u2026')
    block('tool block (open) end', 16, '152543.989', 'Click to collapse', 'Click to collapse', 3, lambda eq, k: 'UNEXPLAINED',
          our_off=-1, cap_off=-1)
    # The scanner: our frames against kilo's hint row frames (155450-155459), glyphs and colors.
    stamps = sorted(p.name[len('kilo-20261219-'):-5] for p in args.captures.glob('kilo-20261219-15545*.ansi'))
    frames = {}
    for stamp in stamps:
        row = cap(stamp)[HEIGHT - 2]
        frames[stamp] = row[3:11]
    for step in (6, 7, 8):
        mine = ours(step)[HEIGHT - 7][3:11]
        glyphs = ''.join(c[0] for c in mine)
        same = [st for st, f in frames.items() if ''.join(c[0] for c in f) == glyphs]
        if same:
            f = frames[same[0]]
            diffs = [x + 3 for x in range(8) if mine[x][1:3] != f[x][1:3]]
            out.append(f'scanner step{step} {glyphs}: same glyphs as kilo {same[0]}; colors ' +
                       ('match' if not diffs else f'differ at cols {diffs}: ours {[c[1] for c in mine]} kilo {[c[1] for c in f]}; '
                        'the same cells in the other direction: kilo\'s frame moves left (head at col 3, tail to the right), '
                        'ours moves right; kilo also blends its idle cells (#64605d) behind the tail, ours keeps scanner_idle'))
        else:
            out.append(f'scanner step{step} {glyphs}: no kilo frame with these glyphs among {len(frames)} captures '
                       f'(kilo: {", ".join(sorted(set("".join(c[0] for c in f) for f in frames.values())))}); '
                       'kilo also holds and fades out at the ends; ours bounces without the hold (Task 57/K9 builds the fuller spinner)')
    out += ['', f'Total: {total[0]}/{total[1]} compared rows match cell by cell', '',
            'Layout differences (not compared cell by cell):',
            '- kilo anchors the conversation at the bottom of the screen; ours starts at the top, below the title row.',
            "- kilo's composer is a panel with its own bar and the hint row under it; ours keeps the noctium input bar, Input pane",
            '  and footer (the scanner and "F6 interrupt" sit in the input bar, at the same columns as kilo\'s hint row).',
            '- the questions panel ("→ N answered") is not built (no question tool in SweAgent yet).',
            "- Thought label: kilo shows \"Thought · 2.1s\" closed and \"- Thought: 779ms\" open; ours shows \"+ Thought: …\" closed",
            '  (the + marks it as openable, as kilo does on hover) and "- Thought: …" open.',
            "- exit summary: see exit-summary.txt (kilo prints its own logo and \"kilo -s <id>\"; ours a BZR logo and the full command)."]
    return '\n'.join(out) + '\n'


def kilo_exit_summary(sock, work, result, root, launch):
    # The pane's shell shows what the app printed after it left the alternate screen.
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        pane = tmux(sock, 'capture-pane', '-t', 'probe', '-p', '-J').decode()
        if 'Session ' in pane and '--session' in pane:
            break
        time.sleep(.1)
    ansi = tmux(sock, 'capture-pane', '-t', 'probe', '-p', '-J', '-e').decode()
    lines = [l.rstrip() for l in pane.split('\n') if l.strip()]
    if len(lines) != 3:
        raise RuntimeError(f'exit summary is not three rows: {lines!r}; artifacts: {root}')
    logo = [l[2:16] for l in lines]
    m = re.fullmatch(r'Session ([A-Za-z0-9_-]+)', lines[1][19:])
    command = lines[2][19:]
    if lines[0][19:] != 'kilo' or not m or not command.endswith(' --session ' + m.group(1)):
        raise RuntimeError(f'exit summary rows: {lines!r}; artifacts: {root}')
    sid = m.group(1)
    catalog = (work.parent / 'sessions' / 'catalog.json').read_text()
    if sid not in catalog:
        raise RuntimeError(f'exit summary session id {sid} is not in the catalog; artifacts: {root}')
    rows = styled_cells(ansi)
    nonblank = [r for r in rows if ''.join(c[0] for c in r).strip()]
    bad = [f'{c[0]!r}' for r in nonblank for c in r[2:16] if c[0] != ' ' and c[1:4] != role_cell('exit_logo', None)[:3]]
    if bad or nonblank[0][19][1:4] != role_cell('exit_text', None)[:3] or nonblank[2][19][1:4] != role_cell('exit_muted', None)[:3]:
        raise RuntimeError(f'exit summary colors are not the exit_* roles; artifacts: {root}')
    # The id is random and each run has its own fake HOME: the evidence names them <id> and
    # <home>, so both runs are byte-identical.
    if f'HOME={shlex.quote(str(work / "home"))} ' not in command:
        raise RuntimeError(f'the exit summary command does not name the replay HOME: {command!r}; artifacts: {root}')
    (result / 'exit-summary.txt').write_text('\n'.join(lines).replace(sid, '<id>').replace(str(work / 'home'), '<home>') + '\n' +
        f'\nlogo cells: exit_logo {role_cell("exit_logo", None)}; name/id: exit_text; command: exit_muted\n'
        '\nkilo (EXIT-SUMMARY.note): its block logo, then "New session - <time>" and "kilo -s <id>".\n'
        'Ours: a BZR block logo, the thread name, "Session <id>" and the full reopen command\n'
        '(the fake HOME and workspace, executable path, --theme, the replay switch and --session <id>).\n')
    # Run the printed command (with the replay's dump settings): it opens the thread directly.
    env = launch(1).split(' ' + shlex.quote(str(binary)))[0]
    env = env.replace(shlex.quote(str(work / 'dump')), shlex.quote(str(work / 'dump' / 'reopen')))
    (work / 'reopen.sh').write_text(env + ' ' + command + '\n')
    (work / 'go2').write_text('')
    state = wait_state(sock, work / 'dump' / 'reopen', b'Thread: kilo')
    for name in (b'$ seq 1 14', b'Click to expand', b'The command printed the numbers'):
        if name not in state[0]:
            raise RuntimeError(f'--session did not open the thread with its history ({name!r}); artifacts: {root}')
    # The turn's duration is kept with the session (AgentSessionInfo::view), not only in the first run.
    if b'fake/model \xc2\xb7 0ms' not in state[0]:
        raise RuntimeError(f'--session lost the turn duration (\xb7 0ms); artifacts: {root}')
    for ext, data in zip(('txt', 'ansi', 'dump.txt', 'attrs'), state):
        (result / f'reopen.{ext}').write_bytes(data)
    # The reopened thread has a real focus (the Input pane, as the footer says): Esc moves it to
    # History, a second Esc leaves to the list.
    if b'FocusHistory:ESC' not in state[0]:
        raise RuntimeError(f'--session: the footer does not name the Input focus; artifacts: {root}')
    tmux(sock, 'send-keys', '-t', 'probe', 'Escape')
    wait_state(sock, work / 'dump' / 'reopen', b'Rename:n')
    tmux(sock, 'send-keys', '-t', 'probe', 'Escape')
    wait_state(sock, work / 'dump' / 'reopen', b'Quit:ESC')
    tmux(sock, 'send-keys', '-t', 'probe', 'Escape')
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline and not (work / 'exit-code2').exists():
        time.sleep(.1)
    if not (work / 'exit-code2').exists() or (work / 'exit-code2').read_text().strip() != '0':
        raise RuntimeError(f'the reopened app did not exit successfully; artifacts: {root}')
    again = [l.rstrip() for l in tmux(sock, 'capture-pane', '-t', 'probe', '-p', '-J').decode().split('\n') if l.strip()]
    if again != lines:
        raise RuntimeError(f'the second exit summary differs: {again!r}; artifacts: {root}')

# ---- --kilo-composer: the steps, role checks and the capture comparison ----

MID = '\u00b7'.encode()


def mode_line(word):
    # The composer's mode line: the mode word, two spaces, '·' and the model (fake sessions name
    # no provider).
    return f'{word}  \u00b7 fake/model'.encode()


KC_STEPS = {}  # name -> step index, filled by kilo_composer_steps


def kilo_composer_steps():
    footer = lambda mode, tail='': f'\u25a3  {mode} \u00b7 fake/model{tail}'.encode()
    named = [
        ('list', (None, b'Quit:ESC', (b'Thread#',), ())),
        (None, ('n', NAME_BOX, (), ())),
        (None, ('TEXT:kilo', NAME_BOX, (b'kilo',), ())),
        (None, ('Enter', b'Archive:a', (('idle', 'kilo'),), (NAME_BOX,), 'kilo')),
        # The thread: the composer panel in Code mode.
        ('code', ('Enter', b'FocusHistory:ESC', (b'Thread: kilo', mode_line('Code')), (b'Thread#',))),
        (None, ('TEXT:hello', b'hello', (), ())),
        # The answer reports kilo-sized usage: 21.4K in.
        ('answer', ('C-d', b'[tokens:{in:21.40K out:120}]', (b'Hello! How can I help?', footer('Code', ' \u00b7 0ms')), ())),
        # '/': the slash popup lists every command above the composer.
        ('slash', ('/', b'/workspace', (b'/compact', b'/copy', b'/config', b'/exit', b'/help', b'/rename'), ())),
        ('slash filtered', ('TEXT:com', '  \u2503  /com'.encode(), (b'/compact',), (b'/copy', b'/help', b'/workspace'))),
        # Enter runs /compact: the divider and a footer without a duration while it runs (held).
        ('compacting', ('Enter', footer('Compaction'), (' Compaction \u2500'.encode(), b'F6 interrupt',
                                                     b'[tokens:{in:21.40K out:120}]'),
                        (b'/compact', b'Next: wait', footer('Compaction', ' \u00b7')))),
        # F6 releases the fake provider: the summary starts the new context; the counter drops.
        ('compacted', ('F6', b'[tokens:{in:2.00K out:0}]', (b'Next: wait for the user', footer('Compaction', ' \u00b7 1m 0s')),
                       (b'F6 interrupt',))),
        # Tab: Ask, Debug, Orchestrator, Plan (Code wraps around later).
        ('ask', ('Tab', mode_line('Ask'), (), (mode_line('Code'),))),
        ('debug', ('Tab', mode_line('Debug'), (), ())),
        ('orchestrator', ('Tab', mode_line('Orchestrator'), (), ())),
        ('plan', ('Tab', mode_line('Plan'), (), ())),
        # '!': shell mode (amber bar, "Shell", "esc exit shell mode").
        ('shell', ('!', b'esc exit shell mode', ('  \u2503  Shell'.encode(),), (mode_line('Plan'),))),
        ('shell typed', ('TEXT:seq 1 12', b'seq 1 12', (b'esc exit shell mode',), ())),
        # Enter: the approval gate (approvals on) asks first.
        ('approval', ('Enter', b'Run this shell command?', (b'$ seq 1 12', b'Yes, run it'), ())),
        # Yes: the result block; no model request, the counter unchanged; back to Plan.
        ('shell result', ('Enter', b'Click to expand', (b'$ seq 1 12', '\u2026'.encode(), footer('Plan'), mode_line('Plan'),
                                                        b'[tokens:{in:2.00K out:0}]'),
                          (b'Run this shell command?', b'esc exit shell mode', b'F6 interrupt', footer('Plan', ' \u00b7')))),
        ('code again', ('Tab', mode_line('Code'), (), (mode_line('Plan'),))),
        (None, ('Escape', b'Rename:n', (), ())),
        # A mouse drag over the answer: inverted, copied (OSC 52), "Copied to clipboard".
        ('selection', ('DRAG:Hello! How can I help?', b'Copied to clipboard', (), ())),
        # The next key ends the toast (5 s on the fake clock, which moves a minute per key).
        ('toast gone', ('F8', b'Rename:n', (b'Hello! How can I help?',), (b'Copied to clipboard',))),
        (None, ('Escape', b'Quit:ESC', (('idle', 'kilo'),), (b'Thread: kilo',), 'kilo')),
        (None, ('c', b'Configuration:', CONFIG_MENU, ())),
        (None, ('Enter', b'LLM config:', (b'Vendor [openrouter]', b'Model [openai/gpt-6.1-terra]'), ())),
        (None, ('Down', b'LLM config:', (), ())),
        # The model picker: the current model selected first, the screen dimmed behind it.
        ('model picker', ('Enter', b'Select model', ('\u25cf openai/gpt-6.1-terra'.encode(), b'Choose enter  Cancel esc'),
                          (b'LLM config:',))),
        ('model search', ('TEXT:luna', picker_search_row('luna'), (b'openai/gpt-5.6-luna', b'openai/gpt-6-luna'),
                          (b'x-ai/grok-4', b'terra'))),
        (None, ('Escape', b'LLM config:', (b'Model [openai/gpt-6.1-terra]',), (b'Select model',))),
        # The vendor picker: ✓ for a vendor with a key, ● for the current one.
        ('provider picker', ('Enter', b'Connect a provider', ('\u2713 OpenAI'.encode(), '\u25cf OpenRouter'.encode()),
                             (b'LLM config:',))),
        (None, ('Escape', b'LLM config:', (), (b'Connect a provider',))),
        (None, ('Escape', b'Configuration:', (), (b'LLM config:',))),
        (None, ('Escape', b'Quit:ESC', (('idle', 'kilo'),), (b'Configuration:',), 'kilo')),
        # ctrl+p (Task49): the command palette of the thread list, from the command table.
        ('palette list', ('C-p', b'Search threads', (b'Commands', b'New thread', b'Import a session', b'esc, f10'),
                          (b'ctrl+d, f5',))),
        (None, ('Escape', b'Quit:ESC', (('idle', 'kilo'),), (b'Search threads',), 'kilo')),
        (None, ('Enter', b'Rename:n', (b'Thread: kilo', mode_line('Code')), (b'Thread#',))),
        # In the thread (History focus, as it was left): its commands in sections with their keys.
        # The list is taller than the viewport and kilo scrolls it: the top shows Thread/Prompt
        # with a ▼ cue; a page step moves ten items at a time (kilo's dialog.select.page_down runs
        # move(10)), so Page down lands on Restore the last stash and wraps to the top past the end.
        ('palette thread', ('C-p', b'ctrl+d, f5', (b'Commands', b'/compact'), (b'Search threads',)),),
        ('palette paged', ('NPage', b'Restore the last stash /unstash', (), ()),),
        # Typing filters (fuzzy); Enter runs the picked command (Tab's mode cycle: Code -> Ask).
        ('palette filtered', ('TEXT:mode', FILTER_APPLIED, (b'Cycle the agent mode', b'Shell mode'),
                              (b'ctrl+d, f5', b'Jump to the end'))),
        ('palette ran', ('Enter', mode_line('Ask'), (), (b'Cycle the agent mode', mode_line('Code')))),
        # /help is the same palette.
        (None, ('i', b'FocusHistory:ESC', (), ())),
        (None, ('TEXT:/help', '  \u2503  /help'.encode(), (), ())),
        ('help palette', ('Enter', b'ctrl+d, f5', (b'Commands',), ('  \u2503  /help'.encode(),))),
        # Esc: the palette closes; the history row it covered shows again (a lone ESC reaches
        # the app after the terminal's escape timeout, so the marker is that row).
        (None, ('Escape', b'Nothing is in progress.', (mode_line('Ask'),), (b'ctrl+d, f5',))),
        (None, ('Escape', b'Rename:n', (), ())),
        (None, ('Escape', b'Quit:ESC', (('idle', 'kilo'),), (b'Thread: kilo',), 'kilo')),
    ]
    for i, (name, _) in enumerate(named):
        if name:
            KC_STEPS[name] = i
    return [st for _, st in named]


# ---- --session-actions (Task50): delete, move and the threads picker ----

SA_ROLE_STEP = {}


def session_actions_steps():
    work, here, away = str(root / 'tools-work').encode(), str(repo).encode(), str(root / 'elsewhere').encode()
    # The current folder of the move chooser: "*" after it (popup box) or the dot (picker).
    cur = lambda path: '\u25cf '.encode() + path if PICKER else path + b'*'
    ask = lambda name: b'Delete thread "' + name + b'"?'
    busy = b'the thread is busy; stop it before '
    # A row of the picker (its text from cell 12), not the dimmed thread list behind it.
    item = lambda text: b'\n' + b' ' * 12 + text
    steps = [
        (None, b'Quit:ESC', (b'Thread#',), ()),
        ('n', NAME_BOX, (), ()),
        ('TEXT:alpha', NAME_BOX, (b'alpha',), ()),
        ('Enter', b'Archive:a', (('idle', 'alpha'),), (NAME_BOX,), 'alpha'),
        ('n', NAME_BOX, (), ()),
        ('TEXT:beta', NAME_BOX, (b'beta',), ()),
        ('Enter', b'Archive:a', (('idle', 'alpha'), ('idle', 'beta')), (NAME_BOX,), 'beta'),
        ('n', NAME_BOX, (), ()),
        ('TEXT:gamma', NAME_BOX, (b'gamma',), ()),
        ('Enter', b'Archive:a', (('idle', 'gamma'),), (NAME_BOX,), 'gamma'),
        # beta runs: its prompt is held by the fake provider until F6.
        ('F7', b'Archive:a', (), (), 'beta'),
        ('Enter', b'SESSION beta ready', (b'Prompt beta',), (b'Thread#',)),
        ('C-d', b'SESSION beta running', (), ()),
        ('F4', b'Quit:ESC', (('running', 'beta'),), (b'SESSION beta',), 'beta'),
        # d: the question, No focused; Yes: the runtime refuses a running thread, which stays.
        ('d', ask(b'beta'), (b'Yes, delete it', b'No, keep it (ESC)', b'Its conversation is deleted for good.'), ()),
        ('Up', ask(b'beta'), (), ()),
        ('Enter', b'Delete failed: ' + busy + b'deleting it', (), (ask(b'beta'),)),
        ('Enter', b'Quit:ESC', (('running', 'beta'),), (b'Delete failed',), 'beta'),
        # m: the workspace folders (its own first); another one: refused while it runs.
        ('m', b'Move thread', (cur(work), here, b'Another folder...'), ()),
        ('Down', b'Move thread', (), ()),
        ('Enter', b'Move failed: ' + busy + b'moving it', (), (b'Another folder...',)),
        ('Enter', b'Quit:ESC', (('running', 'beta'),), (b'Move failed',), 'beta'),
        # gamma: ESC and Enter on No keep it; Yes deletes it and the selection moves up.
        ('F8', b'Archive:a', (), (), 'gamma'),
        ('d', ask(b'gamma'), (), ()),
        ('Escape', b'Quit:ESC', (('idle', 'gamma'),), (ask(b'gamma'),), 'gamma'),
        ('d', ask(b'gamma'), (), ()),
        ('Enter', b'Quit:ESC', (('idle', 'gamma'),), (ask(b'gamma'),), 'gamma'),
        ('d', ask(b'gamma'), (), ()),
        ('Up', ask(b'gamma'), (), ()),
        ('Enter', b'Quit:ESC', (('idle', 'alpha'), ('running', 'beta')), (b'gamma',), 'beta'),
        # alpha: to the repository, then to a folder typed in; then its chooser starts there.
        ('F7', b'Archive:a', (), (), 'alpha'),
        ('m', b'Move thread', (cur(work), here), ()),
        ('Down', b'Move thread', (), ()),
        ('Enter', b'Quit:ESC', (('idle', 'alpha'),), (b'Move thread',), 'alpha'),
        ('m', b'Move thread', (cur(here), work, b'Another folder...'), ()),
        ('Down', b'Move thread', (), ()),
        ('Down', b'Move thread', (), ()),
        ('Enter', b'Enter the path of a folder (ESC to cancel):', (), (b'Move thread',)),
        ('TEXT:' + away.decode(), away, (), ()),
        ('Enter', b'Quit:ESC', (('idle', 'alpha'),), (b'Enter the path',), 'alpha'),
        ('m', b'Move thread', (cur(away), here, work), ()),
        ('Escape', b'Quit:ESC', (('idle', 'alpha'),), (b'Move thread',), 'alpha'),
    ]
    if PICKER:
        SA_ROLE_STEP['confirm'] = len(steps) + 1
        SA_ROLE_STEP['picker'] = len(steps)
        SA_ROLE_STEP['rename'] = len(steps) + 6
        steps += [
            # l: the threads picker, newest first (beta), the selection on the list's thread (alpha).
            ('l', b'delete ctrl+d  rename ctrl+r', (b'Threads', b'Today', b'beta running', item(b'alpha')), ()),
            # ctrl+d marks it, a second ctrl+d deletes it; the picker comes back without it.
            ('C-d', b'Press ctrl+d again to confirm', (b'beta running',), (item(b'alpha'),)),
            ('C-d', b'delete ctrl+d', (b'beta running',), (item(b'alpha'), b'Press ctrl+d again')),
            # beta runs: marked, then refused, and still listed.
            ('C-d', b'Press ctrl+d again to confirm', (), (b'beta running',)),
            ('C-d', b'Delete failed: ' + busy + b'deleting it', (), (b'Press ctrl+d again',)),
            ('Enter', b'beta running', (b'delete ctrl+d',), (b'Delete failed',)),
            # ctrl+r renames it at once; the picker comes back with the new name.
            ('C-r', NAME_BOX, (b'beta',), (b'delete ctrl+d',)),  # SA_ROLE_STEP['rename']
            ('TEXT:renamed', NAME_BOX, (b'renamed',), ()),
            ('Enter', b'renamed running', (b'delete ctrl+d',), (NAME_BOX,)),
            # Enter opens it; in its History pane l shows the picker with the dot on it.
            ('Enter', b'Thread: renamed | workspace: (not configured)', (b'Prompt beta',), (b'delete ctrl+d',)),
            ('BTab', b'Focus: composer', (), ()),
            ('Escape', b'Focus: transcript', (), ()),
            ('l', b'delete ctrl+d', ('\u25cf renamed running'.encode(),), ()),
            ('Escape', b'Thread: renamed', (), (b'delete ctrl+d',)),
            ('F6', b'SESSION renamed completed', (), ()),
            ('F4', b'Quit:ESC', (('idle', 'renamed'),), (b'SESSION renamed',), 'renamed'),
            ('d', ask(b'renamed'), (), ()),
            ('Up', ask(b'renamed'), (), ()),
            ('Enter', b'Quit:ESC', (b'Thread#',), (b'renamed', ask(b'renamed'))),
        ]
    else:
        steps += [
            # Without picker panels l does nothing.
            ('l', b'Quit:ESC', (('idle', 'alpha'),), (b'delete ctrl+d', b'Threads'), 'alpha'),
            ('F8', b'Archive:a', (), (), 'beta'),
            ('Enter', b'SESSION beta running', (), (b'Thread#',)),
            ('F6', b'SESSION beta completed', (), ()),
            ('F4', b'Quit:ESC', (('idle', 'beta'),), (b'SESSION beta',), 'beta'),
            ('d', ask(b'beta'), (), ()),
            ('Up', ask(b'beta'), (), ()),
            ('Enter', b'Quit:ESC', (('idle', 'alpha'),), (b'beta',), 'alpha'),
        ]
    return steps


def session_actions_checks(result, steps):
    # The catalog and the conversation files after the run; the picker roles (kilo).
    failures, report = [], []
    catalog = json.loads((root / 'sessions' / 'catalog.json').read_text())
    sessions = catalog.get('sessions', [])
    files = lambda folder: sorted(p.name for p in (folder / '.sweagent' / 'sessions').glob('*.json')) \
        if (folder / '.sweagent' / 'sessions').is_dir() else []
    away = root / 'elsewhere'
    if PICKER:
        want = []
    else:
        want = [('alpha', str(away), str(away))]
    got = [(s['name'], s['workspace_dir'], s.get('linked_workspace', '')) for s in sessions]
    if got != want:
        failures.append(f'catalog sessions {got}, expected {want}')
    left = {'tools-work': files(root / 'tools-work'), 'repo': files(repo), 'elsewhere': files(away)}
    if PICKER:
        ok_files = not any(left.values())
    else:
        alpha_id = sessions[0]['id'] if sessions else None
        ok_files = not left['tools-work'] and not left['repo'] and left['elsewhere'] == [f'{alpha_id}.json']
    if not ok_files:
        failures.append(f'conversation files left: {left}')
    report.append(f'catalog after the run: {[(n, w.replace(str(root), "ROOT"), l.replace(str(root), "ROOT")) for n, w, l in got]}')
    report.append('conversation files: ' + ', '.join(f'{k}: {len(v)}' for k, v in left.items()))
    if PICKER:
        row_of = lambda step, text: next(i for i, line in enumerate((result / f'step{step}.txt').read_text().splitlines())
                                         if text in line)
        y = row_of(SA_ROLE_STEP['confirm'], 'Press ctrl+d again to confirm')
        lines, failed = check_roles('confirm', (result / f'step{SA_ROLE_STEP["confirm"]}.ansi').read_bytes(),
                                    [(y, 'Press ctrl+d again to confirm', 'picker_selected_text', 'picker_danger')])
        report += lines
        failures += failed
        y = row_of(SA_ROLE_STEP['picker'], 'Threads')
        lines, failed = check_roles('picker', (result / f'step{SA_ROLE_STEP["picker"]}.ansi').read_bytes(),
                                    [(y, 'Threads', 'picker_title', 'picker_bg')])
        report += lines
        failures += failed
    # The rename box opens with the name selected; the popup input's selection is EditString's own
    # highlight, not a theme role (as in the thread view's rename): a known gap, left out here.
    skip = (f'step{SA_ROLE_STEP["rename"]}.ansi',) if PICKER else ()
    foreign = foreign_colors(result, skip)
    report.append('colors that are not theme roles: ' + (', '.join(f'{k} ({v})' for k, v in foreign.items()) or 'none') +
                  (f' (not checked: {skip[0]}, the rename box with its selected name)' if skip else ''))
    failures += [f'color {k} in {v} is not a theme role' for k, v in foreign.items()]
    (result / 'session-actions-checks.txt').write_text('\n'.join(report) + '\n')
    if failures:
        raise RuntimeError('session actions: ' + '; '.join(failures) + f'; artifacts: {root}')


def kilo_composer_checks(result, root, drag):
    failures, report = [], []
    cells = lambda name: styled_cells((result / f'step{KC_STEPS[name]}.ansi').read_text(encoding='utf-8'))
    text = lambda name: (result / f'step{KC_STEPS[name]}.txt').read_text().split('\n')
    def expect(name, y, x0, x1, ink, paper, what, chars=True):
        # Cells x0..x1 of row y carry these roles (blank cells: the paper only).
        rows = cells(name)
        row = rows[y] if y < len(rows) else []
        want = role_cell(ink, paper) if ink else None
        bad = []
        for x in range(x0, x1 + 1):
            c = row[x] if x < len(row) else (' ', 39, 49, False, False, False)
            if ink and c[0] != ' ' and chars and (c[1:] != want if paper else c[1] != want[0] or c[3:] != want[2:]):
                bad.append((x, c))  # without a paper role: the ink and the attributes
            elif paper and c[2] != role_color(paper, 'bg'):
                bad.append((x, c))
        line = f'{name} row {y} cols {x0}-{x1} {what}: {ink or "-"}/{paper or "-"} ' + (
            'match' if not bad else f'differs at col {bad[0][0]} ({bad[0][1]!r})')
        report.append(line)
        if bad:
            failures.append(line)
    # 1. The slash popup: rows 38..46 above the input bar (row 47), bars at 2 and 101. The panel
    # grows up from the bar, so with the nine commands (/unstash and /stashes came with the stash
    # work) the first row sits two rows higher than the old seven-command layout.
    t = text('slash')
    if [l[4:14].rstrip() for l in t[38:47]] != ['/compact', '/copy', '/config', '/exit', '/help',
                                                '/rename', '/workspace', '/unstash', '/stashes']:
        failures.append(f'slash popup rows: {t[38:47]!r}')
    for y in range(38, 47):
        expect('slash', y, 2, 2, 'picker_border', None, 'left bar')
        expect('slash', y, 101, 101, 'picker_border', None, 'right bar')
    # The dropdown's selected row: dark text, not bold (153839.186), on the amber bar.
    expect('slash', 38, 3, 100, None, 'picker_selected_bg', 'selected /compact')
    row = cells('slash')[38]
    plain = [c for c in row[4:51] if c[0] != ' ' and (c[1] != role_color('picker_selected_text', 'fg') or c[3])]
    report.append(f'slash row 38 selected /compact text: ' + ('dark, not bold: match' if not plain else f'differs {plain[0]!r}'))
    if plain:
        failures.append(report[-1])
    expect('slash', 39, 3, 100, None, 'picker_bg', 'row paper')
    expect('slash', 39, 4, 8, 'picker_text', 'picker_bg', 'name')
    expect('slash', 39, 36, 72, 'picker_muted', 'picker_bg', 'description')
    t = text('slash filtered')
    if not (t[46].startswith('  \u2503 /compact') and '/copy' not in '\n'.join(t[:47])):
        failures.append(f'filtered slash popup: {t[44:47]!r}')
    # 2. /compact: the divider in the divider role across cells 2..101; the counter before and after.
    t = text('compacting')
    y = next((i for i, l in enumerate(t) if ' Compaction \u2500' in l), None)
    if y is None:
        failures.append('no compaction divider')
    else:
        rule = t[y][2:102]
        if rule != '\u2500' * 44 + ' Compaction ' + '\u2500' * 44:
            failures.append(f'divider text {t[y]!r}')
        expect('compacting', y, 2, 101, 'divider', None, 'divider')
    nav = lambda name: text(name)[HEIGHT - 1]
    if '[tokens:{in:21.40K out:120}]' not in nav('compacting') or '[tokens:{in:2.00K out:0}]' not in nav('compacted'):
        failures.append(f'counter: {nav("compacting")!r} -> {nav("compacted")!r}')
    report.append(f'counter: {nav("answer").split()[-2]} before /compact, {nav("compacted").split()[-2]} after')
    # 3. Modes: the bar (rows 48..51, cell 2) and the mode word (row 51, cell 5) in the mode's role;
    # the panel paper; the bottom edge.
    for name, word, role in (('code', 'Code', 'mode_code'), ('ask', 'Ask', 'mode_ask'), ('debug', 'Debug', 'mode_debug'),
                             ('orchestrator', 'Orchestrator', 'mode_orchestrator'), ('plan', 'Plan', 'mode_plan'),
                             ('code again', 'Code', 'mode_code'), ('shell', 'Shell', 'mode_shell')):
        for y in range(48, 52):
            expect(name, y, 2, 2, role, None, 'bar')
            expect(name, y, 3, 101, None, 'composer_bg', 'panel paper')
        expect(name, 51, 5, 4 + len(word), role, 'composer_bg', f'mode word {word}')
        expect(name, 52, 2, 2, role, None, 'edge')
        expect(name, 52, 3, 101, 'composer_bg', None, 'edge')
        if text(name)[51][5:5 + len(word)] != word:
            failures.append(f'{name}: mode line {text(name)[51]!r}')
    expect('plan', 51, 13, 22, 'picker_text', 'composer_bg', 'model')
    t = text('shell')
    if not t[HEIGHT - 7].rstrip().endswith('esc exit shell mode' + 'O\u2082'):
        failures.append(f'shell hint row {t[HEIGHT - 7]!r}')
    expect('shell', HEIGHT - 7, 83, 85, 'picker_text', 'status_bg', 'hint key')
    expect('shell', HEIGHT - 7, 87, 101, 'picker_muted', 'status_bg', 'hint label')
    # 4. The shell result: ten lines, … and Click to expand; no user panel; the footer has no
    # duration; the provider got no request (the counter did not move).
    t = text('shell result')
    nums = [l[5:].strip() for l in t if re.fullmatch(r'  \u2503  \d+\s*', l[:HEIGHT * 2])]
    if nums != [str(i) for i in range(1, 11)]:
        failures.append(f'shell result lines {nums}')
    if any(l.startswith('  \u2503  seq 1 12') for l in t):
        failures.append('the shell command shows as a user message')
    if not any(l.rstrip() == '     \u25a3  Plan \u00b7 fake/model' for l in t):
        failures.append('the shell footer is not "\u25a3  Plan \u00b7 fake/model" without a duration')
    if nav('shell result') != nav('compacted'):
        failures.append('the shell command changed the counter')
    # 5. Selection and toast: the dragged cells inverted, the toast in the top-right corner,
    # the clipboard (tmux's buffer via OSC 52).
    x0, y, x1 = drag
    expect('selection', y, x0, x1 - 1, 'selection_text', 'selection_bg', 'selected text')
    expect('selection', y, x1, x1 + 2, None, None, 'after the selection')
    for yy in (2, 3, 4):
        expect('selection', yy, 77, 77, 'toast_bar', 'toast_bg', 'toast left bar')
        expect('selection', yy, 101, 101, 'toast_bar', 'toast_bg', 'toast right bar')
        expect('selection', yy, 78, 100, None, 'toast_bg', 'toast paper')
    expect('selection', 3, 80, 98, 'toast_text', 'toast_bg', 'toast text')
    if text('selection')[3][77:102] != '\u2503  Copied to clipboard  \u2503':
        failures.append(f'toast row {text("selection")[3]!r}')
    clip = (result / f'step{KC_STEPS["selection"]}.clipboard').read_bytes()
    if clip != b'Hello! How can I help?':
        failures.append(f'clipboard {clip!r}')
    report.append(f'clipboard (tmux buffer from OSC 52): {clip.decode()!r}')
    sel = cells('selection')[y]
    after = cells('toast gone')[y]
    if [c[1:3] for c in after[x0:x1]] != [c[1:3] for c in sel[x0:x1]]:
        report.append('the selection stays after the toast')
    # 6. The pickers: title, current dot on the selection bar, the backdrop dimmed.
    t = text('model picker')
    y = next(i for i, l in enumerate(t) if 'Select model' in l)
    expect('model picker', y, 12, 23, 'picker_title', 'picker_bg', 'title')
    expect('model picker', y, 89, 91, 'picker_muted', 'picker_bg', 'esc')
    expect('model picker', y + 2, 12, 17, 'picker_muted', 'picker_bg', 'search placeholder')
    yc = next(i for i, l in enumerate(t) if '\u25cf openai/gpt-6.1-terra' in l)
    expect('model picker', yc, 9, 94, None, 'picker_selected_bg', 'selection bar')
    expect('model picker', yc, 12, 31, 'picker_selected_text', 'picker_selected_bg', 'current model')
    if t[yc][10] != '\u25cf':
        failures.append(f'current dot not at cell 10: {t[yc]!r}')
    nav_bg = role_color('nav_bg', 'bg')
    dim = cells('model picker')[HEIGHT - 1][0]
    if dim[2] != dimmed(nav_bg):
        failures.append(f'backdrop: nav paper {dim[2]} is not {dimmed(nav_bg)} (nav_bg {nav_bg} dimmed)')
    report.append(f'backdrop: nav paper {nav_bg} -> {dim[2]} (black at alpha {BACKDROP})')
    t = text('model search')
    y = next(i for i, l in enumerate(t) if l.startswith(' ' * 12 + 'luna'))
    expect('model search', y, 12, 15, 'picker_muted', 'picker_bg', 'query')
    t = text('provider picker')
    y = next(i for i, l in enumerate(t) if '\u2713 OpenAI' in l)
    expect('provider picker', y, 24, 24, 'picker_ok', 'picker_bg', 'check mark')
    y = next(i for i, l in enumerate(t) if 'Connect a provider' in l)
    expect('provider picker', y, 26, 43, 'picker_title', 'picker_bg', 'title')
    # 7. The command palette (Task49): a 60-cell panel at x 22; the title, the section headings,
    # the selection bar on the first command, the keys right-aligned in the muted role.
    for name in ('palette list', 'palette thread', 'help palette'):
        t = text(name)
        y = next(i for i, l in enumerate(t) if l[26:34] == 'Commands')
        expect(name, y, 26, 33, 'picker_title', 'picker_bg', 'title')
        expect(name, y, 75, 77, 'picker_muted', 'picker_bg', 'esc')
        if t[y][75:78] != 'esc':
            failures.append(f'{name}: title row {t[y]!r}')
        expect(name, y + 2, 26, 31, 'picker_muted', 'picker_bg', 'search placeholder')
        # The replay seeds frecency, so the thread's palette opens on its Recent section (Task51);
        # the thread list has no recall data and still starts with Threads.
        heading = 'Threads' if name == 'palette list' else 'Recent'
        if t[y + 4][26:].rstrip() != heading:
            failures.append(f'{name}: first heading {t[y + 4]!r}')
        expect(name, y + 4, 26, 25 + len(heading), 'picker_section', 'picker_bg', 'section heading')
        expect(name, y + 5, 23, 80, None, 'picker_selected_bg', 'selection bar')
        expect(name, y + 5, 26, 29, 'picker_selected_text', 'picker_selected_bg', 'selected command')
        expect(name, y + 6, 26, 30, 'picker_text', 'picker_bg', 'command')
    t = text('palette thread')
    y = next(i for i, l in enumerate(t) if l[26:35] == 'Interrupt')
    if t[y].rstrip() == '' or t[y][76:78] != 'f6':
        failures.append(f'palette thread: Interrupt row {t[y]!r}')
    expect('palette thread', y, 76, 77, 'picker_muted', 'picker_bg', 'key f6')
    rows = [l[26:78].rstrip() for l in t if l[22:23] == ' ' and l[26:27].strip()]
    report.append('palette thread rows: ' + ' | '.join(r for r in rows if r))
    t = text('palette filtered')
    y = next(i for i, l in enumerate(t) if l[26:34] == 'Commands')
    rows = []
    for l in t[y:]:  # the panel's rows: up to the first two rows without text in it
        if not l[26:78].strip() and rows and not rows[-1].strip():
            break
        rows.append(l[26:78])
    if not any(r.startswith('Cycle the agent mode') and r.rstrip().endswith('tab') for r in rows) or \
            any('ctrl+d, f5' in r for r in rows):
        failures.append(f'palette filtered: {[r for r in rows if r.strip()]!r}')
    report.append('palette filtered by "mode": ' + ' | '.join(r.rstrip() for r in rows if r.strip()))
    (result / 'kilo-composer-checks.txt').write_text('\n'.join(report) + '\n')
    (result / 'capture-compare.txt').write_text(kilo_composer_compare(result))
    if failures:
        (result / 'kilo-composer-failures.txt').write_text('\n'.join(failures) + '\n')
        raise RuntimeError('kilo composer: ' + '; '.join(failures[:12]) + f'; artifacts: {root}')


def kilo_composer_compare(result):
    out = [f'# --kilo-composer --theme {THEME}: our screens against the kilo captures ({WIDTH}x{HEIGHT})', '',
           'Cell by cell: text, fg, bg, bold, italic, underline (blank cells: paper only). Our input bar',
           'stays at row 47, so our composer panel is one row lower than kilo\'s (ours 48-52, kilo 47-51).', '']
    if not args.captures.is_dir():
        return '\n'.join(out + [f'captures not found at {args.captures}; comparison skipped']) + '\n'
    total = [0, 0]
    ours = lambda name: styled_cells((result / f'step{KC_STEPS[name]}.ansi').read_text(encoding='utf-8'))
    cap = lambda stamp: styled_cells(KILO_CAPTURE(stamp).read_text(encoding='utf-8', errors='replace'))
    def block(title, name, stamp, oy, ty, count, reasons, columns=None):
        if not KILO_CAPTURE(stamp).exists():
            out.append(f'{title}: capture {stamp} missing'); return
        lines, same, n = compare_rows(f'{title} ({name} vs {stamp})', ours(name), cap(stamp), oy, ty, count, reasons,
                                      columns)
        out.extend(lines); total[0] += same; total[1] += n
    fake = lambda why: lambda eq, k: why if not eq else 'UNEXPLAINED style difference'
    # Slash popup (153839.186): kilo lists its skills and matches descriptions too; the first row
    # (/compact, selected) is compared as is, the others for their layout.
    block('slash popup, selected row', 'slash filtered', '153839.186', 46, 37, 1,
          lambda eq, k: "our /compact's description is ours" if not eq else
          'kilo paints the right bar on the screen color (12,10,9), ours on the terminal default')
    block('slash popup, other rows (layout)', 'slash', '153839.186', 41, 38, 6,
          fake('other commands (kilo: its skills and commands)'), columns=range(0, 36))
    block('composer with /com', 'slash filtered', '153839.186', 48, 47, 5,
          fake('fake data: our mode is Plan only in the capture (ours: Code) and our model fake/model, no provider'))
    # Compaction (153914.387 running, 153933.786 done).
    block('compaction divider', 'compacting', '153914.387', next(i for i, r in enumerate(ours('compacting'))
          if ' Compaction \u2500' in ''.join(c[0] for c in r)), 43, 1, lambda eq, k: 'UNEXPLAINED')
    block('compaction footer (running)', 'compacting', '153914.387', next(i for i, r in enumerate(ours('compacting'))
          if '\u25a3  Compaction' in ''.join(c[0] for c in r)), 45, 1, fake('fake data: model fake/model (kilo: GLM Flash Latest)'))
    block('compaction footer (done)', 'compacted', '153933.786', next(i for i, r in enumerate(ours('compacted'))
          if '\u25a3  Compaction' in ''.join(c[0] for c in r)), 
          next((i for i, r in enumerate(cap('153933.786')) if '\u25a3  Compaction' in ''.join(c[0] for c in r)), 0), 1,
          fake('fake data: model and the fake clock\'s duration'))
    # Modes (152025.649 notes the colors; the composer rows of 154603.313 show Plan).
    block('composer in Plan mode', 'plan', '154603.313', 48, 47, 5,
          fake('fake data: model fake/model without a provider (kilo: GLM Flash Latest OpenRouter)'))
    # Shell mode (154533.375): the composer, then the hint (kilo's hint row 52, ours the input bar).
    block('shell mode composer', 'shell typed', '154533.375', 48, 47, 5,
          fake('fake data: our command is seq 1 12 (kilo typed ls)'))
    block('shell mode hint', 'shell', '154533.375', HEIGHT - 7, 52, 1,
          lambda eq, k: 'ours: the hint in the input bar (status_bg paper) with its O\u2082 end cap; kilo: its own hint row',
          columns=range(83, 102))
    # The shell result (154603.313): the block and the footer without a duration.
    t = [''.join(c[0] for c in r) for r in ours('shell result')]
    top = next(i for i, l in enumerate(t) if '$ seq 1 12' in l) - 1
    block('shell result block', 'shell result', '154603.313', top, 27, 17,
          fake('fake data: seq 1 12 prints 1..12 (kilo ran ls)'))
    block('shell result footer', 'shell result', '154603.313', top + 18, 45, 1,
          fake('fake data: model fake/model'))
    # Toast and selection (155503.338).
    block('toast', 'selection', '155503.338', 2, 2, 3, lambda eq, k: 'UNEXPLAINED', columns=range(77, 102))
    sel = ours('selection')
    x0, y, x1 = next((x, yy, x + 22) for yy, r in enumerate(sel) for x in [''.join(c[0] for c in r).find('Hello! How')] if x >= 0)
    kilo = cap('155503.338')
    inv = [c[1:3] for r in kilo[30:45] for c in r if c[2] == '#fafaf9' and c[0] != ' ']
    mine = sorted(set(c[1:3] for c in sel[y][x0:x1]))
    out.append(f'selection: our selected cells {mine}; kilo\'s selected cells {sorted(set(inv))} '
               f'({"match" if set(inv) == set(mine) else "differ"})')
    # Pickers (151718.272 model, 151642.004 provider): same geometry (88x29 at 8,13; 60 wide at x 22).
    block('model picker title and search', 'model picker', '151718.272', 13, 13, 4, lambda eq, k: 'UNEXPLAINED',
          columns=range(8, 96))
    block('model picker hint row', 'model picker', '151718.272', 40, 40, 2,
          fake("SweAgent's picker keys (Choose enter, Cancel esc); kilo: Connect provider ctrl+a, Favorite ctrl+f"),
          columns=range(8, 96))
    block('provider picker title and search', 'provider picker', '151642.004', 22, 13, 5, lambda eq, k: 'UNEXPLAINED',
          columns=range(22, 82))
    out += ['', f'Total: {total[0]}/{total[1]} compared rows match cell by cell', '',
            'Layout differences (not compared cell by cell):',
            '- our input bar (noctium\'s, with the scanner) stays at row 47, so the composer panel is rows 48-52 and the',
            '  hint "esc exit shell mode" sits in the input bar; kilo has a hint row under its panel (row 52).',
            '- the slash popup matches command names only; kilo matches descriptions too and lists its skills.',
            "- the model picker lists the vendor's models in one group; kilo groups favorites, Recent and providers.",
            "- the provider picker lists SweAgent's four vendors without sections; kilo: Popular and Providers.",
            '- kilo shows the context size (21.4K (2%)); ours is the noctium counter [tokens:{in:.. out:..}] in the footer',
            '  (after /compact the input is the summary: 2.00K).',
            '- the shell command result footer has no duration in both; ours shows the agent mode (Plan) as kilo does.',
            '- kilo shows a toast for 5 s of wall clock; replays end it at the next key (the fake clock moves a minute per key).']
    return '\n'.join(out) + '\n'


for run in (1, 2):
    result = root / f'replay-{run}'
    result.mkdir()
    work = root / f'work-{run}'
    dump = work / 'dump'
    home = work / 'home'
    dump.mkdir(parents=True)
    home.mkdir()
    if not (args.start_flow or args.thread_view or args.noctium_flow):
        (home / '.sweagent').mkdir()
        dismissed = THREAD_VIEW_HELP + (['first-thread', 'threads'] if args.config or args.tools else [])
        if args.tools:  # the tools replay shows "Running commands:" before the first approval
            dismissed.remove('running-commands')
        if KILO or KC or SA:
            dismissed = THREAD_VIEW_HELP + ['first-thread', 'threads']
        (home / '.sweagent' / 'sweagenttui.json').write_text(
            '{"dismissed_help":%s%s}' % (str(dismissed).replace("'", '"'), ',"show_message_times":true' if KILO else ''))
    if args.start_flow or args.config or args.noctium_flow or KC:
        (home / 'openrouter-models.txt').write_text('\n'.join(MODELS) + '\n')
    if KC:
        # The provider picker's ✓: OpenAI has a (fake) key too.
        (home / 'openai-apikey.txt').write_text(FAKE_KEY.replace('or-v1', 'oa'))
        (home / 'openai-apikey.txt').chmod(0o600)
    if args.config or KC:
        # The captured state: OpenRouter with a key and openai/gpt-6.1-terra. Effort and
        # approvals keep SweAgent's defaults (default, on), so the walk changes them.
        key = home / 'openrouter-apikey.txt'
        key.write_text(FAKE_KEY)
        key.chmod(0o600)
        (home / '.sweagent' / 'settings.yaml').write_text(
            'agent:\n  provider_endpoint: "https://openrouter.ai/api/v1/chat/completions"\n'
            '  api_key: "${file:~/openrouter-apikey.txt}"\n  model_name: "openai/gpt-6.1-terra"\n')
    # The tools replay's session workspace: the same folder in both runs (the approval
    # popup shows it). The app keeps it and its catalog (root/sessions, beside it) for
    # the exit summary's --session command; each run starts empty.
    tools_work = root / 'tools-work'
    for kept in (tools_work, root / 'sessions', root / 'elsewhere', repo / '.sweagent'):
        if kept.exists():
            shutil.rmtree(kept)
    if args.tools or args.noctium_flow or KILO or KC or SA:
        tools_work.mkdir(exist_ok=True)
    if SA:  # the move target typed in
        (root / 'elsewhere').mkdir()
    if args.noctium_flow:  # what noctium's `ls` listed in its sandbox home (150046.825)
        for name in ('shared', 'tmp'):
            (tools_work / name).mkdir(exist_ok=True)
    sock = f'sweagent-replay-{os.getpid()}-{run}'
    try:
        # UPP_TUI_STRICT_FONTS=0: since BazaarCore 1740fc6 a font that is not
        # exactly one cell high paints as error graphics; the app's DocEdit and
        # Label fonts are snapped to cell text instead, as before that commit.
        # Each start-flow launch dumps to its own folder, so a step can only
        # match the screen of the launch it waits for.
        launch_dump = lambda n: dump / str(n) if args.start_flow else dump
        # TZ=UTC: thread times are local times of a fixed fake clock.
        # --kilo-composer: OSC 52 on, outside tmux's passthrough (TMUX unset), so tmux's own
        # set-clipboard takes the copied text into its buffer.
        launch = lambda n: ('env ' + ('-u TMUX UPP_TUI_OSC52=1 ' if KC else '') + 'TERM=xterm-256color TZ=UTC UPP_TUI_STRICT_FONTS=0 HOME=' +
                  shlex.quote(str(home)) + (' SWEAGENT_STYLE_NEGATIVE=1' if args.negative else '') +
                  # A named theme runs in truecolor, so RGB roles reach the capture as given.
                  (' UPP_TUI_COLORS=truecolor' if THEME else '') +
                  (' SWEAGENT_WORKSPACE=' + shlex.quote(str(tools_work)) if args.tools or args.noctium_flow or KILO or KC or SA else '') + ' UPP_TUI_DUMP_INTERVAL=50 UPP_TUI_DUMP_DIR=' +
                  shlex.quote(str(launch_dump(n))) + ' ' + shlex.quote(str(binary)) +
                  (' --theme ' + THEME if THEME else '') +
                  (' --kilo-transcript-replay' if KILO else ' --kilo-composer-replay' if KC else ' --session-actions-replay' if SA else ' --noctium-flow-replay' if args.noctium_flow else ' --start-flow-replay' if args.start_flow else ' --tools-replay' if args.tools else ' --thread-view-replay' if args.thread_view else ' --markdown-replay' if args.markdown or args.negative else ' --viewport-replay' if args.viewport else ' --sessions-replay' if args.sessions or args.thread_list or args.config else ' --replay'))
        if args.start_flow:
            # First start (no key), then a start with the stored key (help only),
            # then a start after "Don't show again" (session list directly).
            for n in (1, 2, 3):
                launch_dump(n).mkdir()
            command = ('cd ' + shlex.quote(str(work)) + ' && ' + launch(1) + '; a=$?; ' + launch(2) + '; b=$?; ' + launch(3) +
                       '; printf "%s %s %s\\n" "$a" "$b" "$?" >' + shlex.quote(str(work / 'exit-code')))
        elif KILO:
            # After the quit the pane stays: its shell shows the exit summary, then runs the
            # printed reopen command (reopen.sh, written by this script) and shows it again.
            (dump / 'reopen').mkdir()
            command = ('cd ' + shlex.quote(str(work)) + ' && ' + launch(1) + '; printf "%s\\n" "$?" >' +
                       shlex.quote(str(work / 'exit-code')) + '; while [ ! -e ' + shlex.quote(str(work / 'go2')) +
                       ' ]; do sleep 0.1; done; clear; sh ' + shlex.quote(str(work / 'reopen.sh')) + '; printf "%s\\n" "$?" >' +
                       shlex.quote(str(work / 'exit-code2')) + '; sleep 60')
        else:
            command = ('cd ' + shlex.quote(str(repo if args.thread_view or args.noctium_flow or SA else work)) + ' && ' + launch(1) +
                       '; printf "%s\\n" "$?" >' + shlex.quote(str(work / 'exit-code')))
        tmux(sock, 'new-session', '-d', '-s', 'keeper', '-x', str(WIDTH), '-y', str(HEIGHT), 'sleep 60')
        tmux(sock, 'set-option', '-g', 'status', 'off')
        tmux(sock, 'set-option', '-g', 'window-size', 'manual')
        if KC:
            tmux(sock, 'set-option', '-g', 'set-clipboard', 'on')
        tmux(sock, 'new-session', '-d', '-s', 'probe', '-x', str(WIDTH), '-y', str(HEIGHT), command)
        if args.viewport:
            tmux(sock, 'pipe-pane', '-t', 'probe', 'cat > ' + shlex.quote(str(work / 'terminal.raw')))
        size = tmux(sock, 'display-message', '-p', '-t', 'probe', '#{pane_width}x#{pane_height}').strip()
        if size != f'{WIDTH}x{HEIGHT}'.encode():
            raise RuntimeError(f'unexpected pane size {size!r}')
        if args.start_flow:
            stars = b'*' * len(FAKE_KEY)
            fake = FAKE_KEY.encode()
            steps = [
                (None, b'Welcome to SweAgent.', (b'Continue', b'Quit'), (b'Thread#',)),
                ('Enter', b'Choose an LLM vendor:', (b'Anthropic', b'Google', b'OpenAI', b'OpenRouter*'), (b'Welcome',)),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Enter', b'Enter your OpenRouter API key (ESC to cancel):', (b'Please visit https://openrouter.ai/keys',), ()),
                ('Escape', b'An API key is required to continue.', (b'Enter API key', b'Change vendor', b'Quit'), ()),
                ('Enter', b'Enter your OpenRouter API key (ESC to cancel):', (), (b'required',)),
                ('TEXT:' + FAKE_KEY, stars, (), (fake,)),
                # No model is configured: the model step lists the fake models file.
                ('Enter', b'Choose a OpenRouter model:', (b'anthropic/claude-haiku-4.5',), (stars,)),
                ('Enter', b'Threads are saved conversations.', (b'OK', b"Don't show again"), (b'Choose a',)),
                ('Enter', b'Quit:ESC', (b'Thread#',), (b'Threads are saved',)),
                # Relaunch with the stored key: vendor and key steps are skipped.
                ('F10', b'Threads are saved conversations.', (), (b'Welcome', b'Choose an LLM vendor')),
                ('Down', b'Threads are saved conversations.', (), ()),
                ('Enter', b'Quit:ESC', (b'Thread#',), (b'Threads are saved',)),
                # Relaunch after "Don't show again": straight to the session list.
                ('F10', b'Quit:ESC', (b'Thread#',), (b'Threads are saved', b'Welcome')),
            ]
        elif args.negative:
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('F2', b'Session 1', (('idle', 'Session 1'),), ()),
                ('F3', b'SESSION Session 1 ready', (b'USER_SENTINEL',), ()),
                ('C-d', b'SESSION Session 1 running', (b'USER_SENTINEL',), ()),
                ('F6', b'```sh', (b'USER_SENTINEL', b'echo hello'), ()),
                ('F12', b'SESSION Session 1 completed', (b'USER_SENTINEL', b'echo hello'), ()),
            ]
        elif args.markdown:
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('F2', b'Session 1', (('idle', 'Session 1'),), ()),
                ('F3', b'SESSION Session 1 ready', (b'Prompt Session 1',), ()),
                ('TAB-SEND', b'SESSION Session 1 running', (b'Prompt Session 1',), ()),
                ('F6', b'```sh', (b'Octium:', b'A **bold** and [link](https://x.test).', b'echo hello'), ()),
                ('F12', b'SESSION Session 1 completed', (b'Octium:', b'A **bold** and [link](https://x.test).', b'```sh', b'echo hello'), ()),
                ('Escape', b'Focus: transcript', (b'Octium:',), ()),
                ('i', b'Focus: composer', (b'Octium:',), ()),
                ('Escape', b'Focus: transcript', (b'Octium:',), ()),
                ('C-a', b'Focus: transcript', (b'Octium:',), ()),
                ('End', b'Focus: transcript', (b'echo hello',), ()),
                ('RESIZE:40x15', b'What can I help with?', (), ()),
                ('F8', b'What can I help with?', (b'echo hello',), ()),
                ('C-a', b'What can I help with?', (), ()),
                ('End', b'What can I help with?', (), ()),
                ('RESIZE:100x30', b'SESSION Session 1 completed', (), ()),
                ('F8', b'SESSION Session 1 completed', (b'echo hello',), ()),
            ]
        elif args.viewport:
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('F2', b'Session 1', (('idle', 'Session 1'),), ()),
                ('F3', b'SESSION Session 1 ready VIEW bottom', (), ()),
                ('F5', b'SESSION Session 1 running VIEW bottom', (b'Prompt Session 1',), ()),
                ('F6', b'SESSION Session 1 completed VIEW bottom', (b'History line 39',), ()),
                ('F7', b'SESSION Session 1 completed VIEW away', (b'History line 14',), ()),
                ('F4', b'Quit:ESC', (('idle', 'Session 1'),), ()),
                ('F3', b'SESSION Session 1 completed VIEW away', (b'History line 14',), ()),
                ('F11', b'SESSION Session 1 running VIEW away', (b'History line 14',), ()),
                ('F6', b'SESSION Session 1 completed VIEW away', (b'History line 14',), ()),
                ('F8', b'SESSION Session 1 completed VIEW bottom', (b'History line 39',), ()),
                ('F11', b'SESSION Session 1 running VIEW bottom', (b'Viewport update',), ()),
                ('F6', b'SESSION Session 1 completed VIEW bottom', (b'History line 39',), ()),
                ('F11', b'SESSION Session 1 running VIEW bottom', (b'Viewport update',), ()),
            ]
        elif args.sessions:
            # A fifth element names the thread row that must carry the cursor paper.
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('F2', b'Session 1', (('idle', 'Session 1'),), (b' done ',)),
                ('F2', b'Session 2', (('idle', 'Session 1'), ('idle', 'Session 2')), (b' done ',), 'Session 2'),
                ('F7', b'Session 1', (), (), 'Session 1'),
                ('F3', b'SESSION Session 1 ready', (b'Prompt Session 1',), (b'Session 2 answer',)),
                ('End', b'SESSION Session 1 ready', (b'Prompt Session 1',), ()),
                ('Enter', b'SESSION Session 1 ready', (b'Prompt Session 1',), ()),
                ('TEXT:draft-line-2', b'SESSION Session 1 ready', (b'draft-line-2',), ()),
                ('Escape', b'Focus: transcript', (), ()),
                ('F4', b'Quit:ESC', (('idle', 'Session 1'), ('idle', 'Session 2')), (), 'Session 1'),
                ('F3', b'SESSION Session 1 ready', (b'draft-line-2',), ()),
                ('TEXT:focus-probe', b'SESSION Session 1 ready', (), (b'focus-probe',)),
                ('BTab', b'Focus: composer', (), ()),
                ('TEXT:cursor-restored', b'Focus: composer', (b'draft-line-2cursor-restored',), ()),
                ('F5', b'SESSION Session 1 running', (b'Prompt Session 1', b'draft-line-2cursor-restored'), (b'Session 2 answer',)),
                ('TEXT:busy-note', b'SESSION Session 1 running', (b'busy-note',), ()),
                ('F5', b'Busy: draft preserved', (b'busy-note',), ()),
                ('F4', b'Quit:ESC', (('running', 'Session 1'), ('idle', 'Session 2')), (), 'Session 1'),
                ('F8', b'Session 2', (), (), 'Session 2'),
                ('F3', b'SESSION Session 2 ready', (b'Prompt Session 2',), (b'Prompt Session 1',)),
                ('F4', b'Quit:ESC', (('running', 'Session 1'),), (), 'Session 2'),
                ('F7', b'Session 1', (), (), 'Session 1'),
                ('F3', b'SESSION Session 1 running', (b'busy-note',), (b'Session 2 answer',)),
                ('F6', b'SESSION Session 1 completed', (b'Session 1 answer',), (b'Session 2 answer',)),
                ('F4', b'Quit:ESC', (('idle', 'Session 1'), ('idle', 'Session 2')), (), 'Session 1'),
                ('F8', b'Session 2', (), (), 'Session 2'),
                ('F11', b'waiting', (('waiting', 'Session 2'),), (b'Session 1 answer',), 'Session 2'),
                ('F3', b'SESSION Session 2 running', (b'Prompt Session 2',), (b'Session 1 answer',)),
                ('F6', b'SESSION Session 2 completed', (b'Session 2 answer',), (b'Session 1 answer',)),
                ('F9', b'SESSION Session 2 failed', (b'Trigger fake failure',), (b'Session 1 answer',)),
                ('F4', b'Quit:ESC', (('idle', 'Session 1'), ('failed', 'Session 2')), (), 'Session 2'),
                ('F7', b'Session 1', (), (), 'Session 1'),
                ('F3', b'SESSION Session 1 completed', (b'Session 1 answer',), (b'Session 2 answer',)),
            ]
        elif args.thread_list:
            name_box = b'Enter new thread name (ESC to cancel):'
            search_box = b'Search threads (case-sensitive, ESC to cancel):'
            tips = b"You've made your first thread."
            steps = [
                (None, b'Quit:ESC', (b'Thread#', b'New:n Search:/'), (b'Archive:a',)),
                ('n', name_box, (), ()),
                ('TEXT:testi', name_box, (b'testi',), ()),
                ('Enter', tips, (b'Archive:a', b"Don't show again"), (), 'testi'),
                ('Enter', b'Archive:a', (('idle', 'testi'),), (tips,), 'testi'),
                ('n', name_box, (), ()),
                ('TEXT:other-thread', name_box, (b'other-thread',), ()),
                ('Enter', b'other-thread', (('idle', 'testi'), ('idle', 'other-thread')), (tips, name_box), 'other-thread'),
                ('/', search_box, (), ()),
                ('TEXT:test', search_box, (), ()),
                ('Enter', b'Exit Search:ESC', (('idle', 'testi'),), (b'other-thread', b'New:n', search_box), 'testi'),
                ('Escape', b'Quit:ESC', (('idle', 'testi'), ('idle', 'other-thread')), (b'Exit Search',), 'testi'),
                ('a', b'Quit:ESC', (('idle', 'other-thread'),), (b'testi',), 'other-thread'),
                ('/', search_box, (), ()),
                ('TEXT:test', search_box, (), ()),
                ('Enter', b'Unarchive:u', (('archived', 'testi'),), (b'other-thread',), 'testi'),
                ('u', b'Archive:a', (('idle', 'testi'),), (b'Unarchive:u',), 'testi'),
                ('Escape', b'Quit:ESC', (('idle', 'testi'), ('idle', 'other-thread')), (), 'testi'),
                ('c', b'Configuration:', (b'LLM config', b'Preferences', b'Security', b'Back'), ()),
                ('Escape', b'Quit:ESC', (b'testi',), (b'Configuration:',), 'testi'),
                # Opening and leaving a thread updates its Last Accessed time.
                ('Enter', b'SESSION testi ready', (b'Thread: testi',), (b'Thread#',)),
                ('F4', b'Quit:ESC', (('idle', 'testi'),), (), 'testi'),
            ]
        elif args.thread_view:
            steps = thread_view_steps(b'Please run ls in shell') + [
                ('Enter', answer2, (tokens2, b'Tool call shell'), (b'Running commands:',)),
                # 14: Esc: History focus and its footer.
                # The counter is clipped at the right edge, as in noctium (150238.459).
                ('Escape', b'Rename:n', (b'FocusInput:i Workspace:w Rename:n Back:ESC [tokens:{in:6.70K',), (b'FocusHistory',)),
                ('n', NAME_BOX, (b'testi',), ()),
                ('TEXT:renamed', NAME_BOX, (b'renamed',), ()),
                ('Enter', b'Thread: renamed | workspace: (not configured)', (), (NAME_BOX,)),
                # 18: w: the workspace intro, then the repository chooser.
                ('w', b'Workspace intro:', (b'no clone, no sandbox',), ()),
                ('Enter', b'A git repository was detected', (str(repo).encode(), b'Yes, use it', b'No, choose another'), ()),
                ('Enter', b'Thread: renamed | workspace: ' + str(repo).encode(), (), (b'A git repository',)),
                ('Escape', b'Quit:ESC', (('idle', 'renamed'),), (b'Thread: renamed',), 'renamed'),
            ]
        elif args.tools:
            name_box = b'Enter new thread name (ESC to cancel):'
            ask = b'Run this shell command?'
            menu = (b'LLM config', b'Preferences', b'Security', b'Back')
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('n', name_box, (), ()),
                ('TEXT:tools', name_box, (b'tools',), ()),
                ('Enter', b'Archive:a', (('idle', 'tools'),), (name_box,), 'tools'),
                ('Enter', b'FocusHistory:ESC', (b'Thread: tools | workspace: (not configured)', b'What can I help with?'), (b'Thread#',)),
                ('TEXT:Please run a shell command', b'Please run a shell command', (), ()),
                # 6: the shell call: first the first-time hint, then the approval popup.
                ('C-d', b'Running commands:', (b'without a sandbox', b'Tool call shell [tools-call-1]'), (ask,)),
                ('Enter', ask, (b"$ printf 'hello from shell 1\\n'", b'Thread: tools', b'Directory: ' + str(root / 'tools-work').encode(),
                                b'Yes, run it', b"Yes, and don't ask again for shell in this thread", b"No, don't run it (ESC)"),
                 (b'Running commands:', b'Tool result')),
                # 8: Yes, run it: the output is the tool result and the model answers with it.
                ('Enter', b'Command output: hello from shell 1', (b'Tool result [tools-call-1]: hello from shell 1', b'What can I help with?'),
                 (ask,)),
                ('TEXT:Please run it again', b'Please run it again', (), ()),
                # 10: the second call asks again (no hint); ESC denies it.
                ('C-d', ask, (b"$ printf 'hello from shell 2\\n'",), (b'Running commands:', b'tools-call-2]: hello')),
                ('Escape', b'The command was denied.', (b'Tool result [tools-call-2]: Error: the user denied this tool call; it was not run.',),
                 (ask, b'hello from shell 2\n')),
                ('Escape', b'Rename:n', (), ()),
                ('Escape', b'Quit:ESC', (('idle', 'tools'),), (b'Thread: tools',), 'tools'),
                # 14: Security: Require approvals off (AgentConfig::mode yolo) applies to the thread.
                ('c', b'Configuration:', menu, ()),
                ('Down', b'Configuration:', (), ()),
                ('Down', b'Configuration:', (), ()),
                ('Enter', b'Security:', (b'Require approvals for running shell commands [on]',), ()),
                ('Enter', b'Require approvals for running shell commands [off]', (), ()),
                ('Escape', b'Configuration:', menu, (b'Security:',)),
                ('Escape', b'Quit:ESC', (('idle', 'tools'),), (b'Configuration:',), 'tools'),
                # 21: the thread reopens with the History focus it was left with; i: Input.
                ('Enter', b'Rename:n', (b'The command was denied.',), (b'Thread#',)),
                ('i', b'FocusHistory:ESC', (), ()),
                ('TEXT:Please run it without asking', b'Please run it without asking', (), ()),
                # 24: no popup: the command runs at once.
                ('C-d', b'Command output: hello from shell 3', (b'Tool result [tools-call-3]: hello from shell 3',), (ask,)),
                ('Escape', b'Rename:n', (), ()),
                ('Escape', b'Quit:ESC', (('idle', 'tools'),), (b'Thread: tools',), 'tools'),
            ]
        elif KILO:
            prompt1, prompt2 = 'please show some markdown styling', 'Please run seq 1 14'
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('n', NAME_BOX, (), ()),
                ('TEXT:kilo', NAME_BOX, (b'kilo',), ()),
                ('Enter', b'Archive:a', (('idle', 'kilo'),), (NAME_BOX,), 'kilo'),
                ('Enter', b'FocusHistory:ESC', (b'Thread: kilo',), (b'Thread#',)),
                ('TEXT:' + prompt1, prompt1.encode(), (), ()),
                # 6: the first reasoning part streams; the Thinking block is closed; the scanner runs.
                ('C-d', b'+ Thinking', (b'F6 interrupt', b'\xe2\x94\x83  ' + prompt1.encode()), (b'Planning a short',)),
                # 7, 8: each key moves the fake clock, and with it the scanner, one step.
                ('F8', b'+ Thinking', (b'F6 interrupt',), ()),
                ('F8', b'+ Thinking', (b'F6 interrupt',), ()),
                # 9, 10: History focus; e opens the Thinking block while it streams.
                ('Escape', b'Rename:n', (b'+ Thinking',), ()),
                ('e', b'- Thinking', (b'Planning a short Markdown sample for the user.',), (b'It should show',)),
                # 11: more reasoning arrives while it is open; it stays open.
                ('F12', b'It should show a heading', (b'- Thinking', b'Planning a short'), (b'+ Thinking',)),
                # 12: the answer: the Thought keeps its open state; the footer has the turn's duration.
                ('F6', b'\xc2\xb7 6m 0s', (b'- Thought: 6m 0s', b'It should show a heading', b'Hello, world!', b'+status: ready'),
                 (b'F6 interrupt', b'Thinking', b'**', b'```')),
                ('i', b'FocusHistory:ESC', (), ()),
                ('TEXT:' + prompt2, prompt2.encode(), (), ()),
                # 15: the shell call (approvals off) prints 14 lines: the block shows ten, then … and Click to expand.
                ('C-d', b'\xc2\xb7 0ms', (b'$ seq 1 14', b'\xe2\x80\xa6', b'Click to expand', b'The command printed the numbers'),
                 (b'Click to collapse', b'F6 interrupt')),
                # 16: a mouse click on Click to expand opens the block.
                ('CLICK:Click to expand', b'Click to collapse', (b'\xe2\x94\x83  14',), (b'Click to expand',)),
                # 17: e (the History focus after the click) closes it again.
                ('e', b'Click to expand', (b'\xe2\x80\xa6',), (b'Click to collapse',)),
                ('Escape', b'Quit:ESC', (('idle', 'kilo'),), (b'Thread: kilo',), 'kilo'),
            ]
        elif KC:
            steps = kilo_composer_steps()
        elif args.noctium_flow:
            # The user's order through the noctium captures, in one run of the app.
            stars = b'*' * len(FAKE_KEY)
            ask = b'Run this shell command?'
            steps = [
                # 0: the start flow without a key: welcome, vendor, key, model, help.
                (None, b'Welcome to SweAgent.', (b'Continue', b'Quit'), (b'Thread#',)),
                ('Enter', b'Choose an LLM vendor:', (b'Anthropic', b'Google', b'OpenAI', b'OpenRouter*'), (b'Welcome',)),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Enter', b'Enter your OpenRouter API key (ESC to cancel):', (b'Please visit https://openrouter.ai/keys',), ()),
                ('TEXT:' + FAKE_KEY, stars, (), (FAKE_KEY.encode(),)),
                # 7: the model step (noctium has none); search picks noctium's model.
                ('Enter', b'Choose a OpenRouter model:', (b'anthropic/claude-haiku-4.5',), (stars,)),
                ('TEXT:6.1-terra', b'Search: 6.1-terra', (b'openai/gpt-6.1-terra',), (b'anthropic/',)),
                ('Enter', b'Threads are saved conversations.', (b'OK', b"Don't show again"), (b'Choose a',)),
                # 10: OK: the empty list; from here the thread view walk.
                ('Enter', b'Quit:ESC', (b'Thread#',), (b'Threads are saved',)),
            ] + thread_view_steps('Please run "ls" in shell')[1:] + [
                # 23: after the hint, the approval popup (noctium runs it in its sandbox unasked).
                ('Enter', ask, (b'$ ls', b'Thread: testi', b'Directory: ' + str(tools_work).encode(), b'Yes, run it'),
                 (b'Running commands:',)),
                # 24: Yes, run it: the real `ls` of the session workspace (shared and tmp, as noctium's
                # sandbox home in 150046.825; the catalog is beside the workspace) and the answer with it.
                ('Enter', b'Command output: shared', (b'Tool result [tools-call-1]: shared', b'shared\ntmp', b'What can I help with?'),
                 (ask, b'catalog.json', b'agent-runtime')),
                # 25: Esc: History focus; w: the workspace intro and the repository chooser.
                ('Escape', b'Rename:n', (b'FocusInput:i Workspace:w Rename:n Back:ESC',), (b'FocusHistory',)),
                ('w', b'Workspace intro:', (b'no clone, no sandbox',), ()),
                ('Enter', b'A git repository was detected', (str(repo).encode(), b'Yes, use it', b'No, choose another'), ()),
                ('Enter', b'Thread: testi | workspace: ' + str(repo).encode(), (), (b'A git repository',)),
                # 29: Esc: back to the list.
                ('Escape', b'Quit:ESC', (('idle', 'testi'),), (b'Thread: testi',), 'testi'),
            ] + config_walk('idle') + [
                # 59: / search "test", Enter, ESC leaves the search; the final ESC quits.
                ('/', SEARCH_BOX, (), ()),
                ('TEXT:test', SEARCH_BOX, (b'test',), ()),
                ('Enter', b'Exit Search:ESC', (('idle', 'testi'),), (b'New:n', SEARCH_BOX), 'testi'),
                ('Escape', b'Quit:ESC', (('idle', 'testi'),), (b'Exit Search',), 'testi'),
            ]
        elif SA:
            steps = session_actions_steps()
        elif args.config:
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('n', NAME_BOX, (), ()),
                ('TEXT:testi', NAME_BOX, (b'testi',), ()),
                ('Enter', b'Archive:a', (('idle', 'testi'),), (NAME_BOX,), 'testi'),
            ] + config_walk('idle')
        else:
            steps = [
                (None, b'Replay ready:', (b' Run the fake tool\n', b' and return its result.\n'), ()),
                ('F5', b'Completed.', (b' Thinking:\n', b' Tool result [smoke-call]:\n',
                                       b' fake tool observation\n', b' Assistant:\n', b' Fake run completed.\n'), ()),
            ]
        current = 1
        click_at = None
        for step, (key, marker, required, absent, *selected) in enumerate(steps):
            if args.start_flow and key == 'F10':
                current += 1 # F10 ends this launch; the next one starts
            if key:
                if key == 'TAB-SEND':
                    tmux(sock, 'send-keys', '-t', 'probe', 'Tab')
                    # With a composer panel Tab is the next agent mode (Ask), not a tab character.
                    wait_state(sock, dump, b'Ask ' if COMPOSER else b'Composer tab inserted')
                    tmux(sock, 'send-keys', '-t', 'probe', 'C-d')
                elif key.startswith('RESIZE:'):
                    width, height = key.removeprefix('RESIZE:').split('x')
                    tmux(sock, 'resize-window', '-t', 'probe', '-x', width, '-y', height)
                    size = tmux(sock, 'display-message', '-p', '-t', 'probe', '#{pane_width}x#{pane_height}').strip()
                    if size != f'{width}x{height}'.encode():
                        raise RuntimeError(f'resize geometry mismatch: {size!r}; artifacts: {root}')
                elif key.startswith('TEXT:'):
                    tmux(sock, 'send-keys', '-t', 'probe', '-l', key[5:])
                elif key.startswith('DRAG:'):
                    # An SGR mouse drag over the text: press on its first cell, motion, release after
                    # its last cell (1-based cells), as a terminal sends it.
                    target = key[5:].encode()
                    lines = state[0].split(b'\n')
                    y = next(i for i, line in enumerate(lines) if target in line)
                    x = len(lines[y][:lines[y].index(target)].decode())
                    end = x + len(key[5:])
                    click_at = (x, y, end)
                    # One event at a time, as a hand moves: the app sees the press before the motion.
                    for event in (f'\x1b[<0;{x + 1};{y + 1}M', f'\x1b[<32;{x + 4};{y + 1}M',
                                  f'\x1b[<32;{end + 1};{y + 1}M', f'\x1b[<0;{end + 1};{y + 1}m'):
                        tmux(sock, 'send-keys', '-t', 'probe', '-l', event)
                        time.sleep(.3)
                elif key.startswith('CLICK:'):
                    # An SGR mouse press and release on the text (1-based cells), as a terminal sends it.
                    target = key[6:].encode()
                    lines = state[0].split(b'\n')
                    y = next(i for i, line in enumerate(lines) if target in line)
                    x = len(lines[y][:lines[y].index(target)].decode())
                    click_at = (x, y)
                    tmux(sock, 'send-keys', '-t', 'probe', '-l', f'\x1b[<0;{x + 1};{y + 1}M\x1b[<0;{x + 1};{y + 1}m')
                else:
                    tmux(sock, 'send-keys', '-t', 'probe', key)
            marker, required, absent = presented(marker), [presented(x) for x in required], [presented(x) for x in absent]
            # --session-actions: a state is taken only once the texts that must be gone are gone
            # (a picker that comes back after an action shows the same marker as before it). The
            # FILTER_APPLIED marker proves its step the same way, wherever absence is the proof.
            waiting_on_absence = marker is FILTER_APPLIED
            state = wait_state(sock, launch_dump(current), None if waiting_on_absence else marker,
                               selected[0] if selected else None,
                               avoid=absent if (SA or waiting_on_absence) else ())
            for expected in required:
                if isinstance(expected, tuple):
                    if not row_has(state[0], *expected):
                        raise RuntimeError(f'step {step}: thread {expected[1]!r} is not {expected[0]!r}; pane: {state[0].decode()!r}; artifacts: {root}')
                elif expected not in state[0]:
                    raise RuntimeError(f'step {step} missing visible text {expected!r}; artifacts: {root}')
            for unexpected in absent:
                if unexpected in state[0]:
                    raise RuntimeError(f'step {step} contains unexpected text {unexpected!r}; artifacts: {root}')
            for ext, data in zip(('txt', 'ansi', 'dump.txt', 'attrs'), state):
                (result / f'step{step}.{ext}').write_bytes(data)
            if KC and key and key.startswith('DRAG:'):
                # What the app copied: tmux's buffer, set from the app's OSC 52 (set-clipboard on).
                deadline = time.monotonic() + 5
                buffer = b''
                while time.monotonic() < deadline:
                    try:
                        buffer = tmux(sock, 'show-buffer')
                        break
                    except subprocess.CalledProcessError:
                        time.sleep(.1)
                (result / f'step{step}.clipboard').write_bytes(buffer)
        if args.viewport:
            import re
            captured = [(result / f'step{n}.txt').read_text() for n in (5, 7, 8, 9)]
            positions = [re.search(r'VIEW away (\d+)/(\d+)', text) for text in captured]
            if any(m is None for m in positions):
                raise RuntimeError(f'missing away position; artifacts: {root}')
            values = [(int(m.group(1)), int(m.group(2))) for m in positions]
            if len({v[0] for v in values}) != 1 or values[3][1] <= values[0][1]:
                raise RuntimeError(f'scrollback moved or content did not grow: {values}; artifacts: {root}')
            if len({"\n".join(row[:79] for row in text.splitlines()[:15]) for text in captured}) != 1:
                raise RuntimeError(f'visible scrollback changed during update; artifacts: {root}')
            if [row.ljust(80)[79] for row in captured[0].splitlines()[1:15]] == [row.ljust(80)[79] for row in captured[3].splitlines()[1:15]]:
                raise RuntimeError(f'scrollbar did not reflect increased history length; artifacts: {root}')
            for n in (4, 10, 11, 12, 13):
                text = (result / f'step{n}.txt').read_text()
                m = re.search(r'VIEW bottom (\d+)/(\d+)', text)
                if m is None or m.group(1) != m.group(2):
                    raise RuntimeError(f'not at bottom in step {n}; artifacts: {root}')
        if args.negative and PANELS:
            # The user's fake label and fence stay literal text in the user panel; only the
            # assistant's answer is styled (its fence hidden, its code in code_text).
            final = (result / 'step5.txt').read_text().splitlines()
            whole = (result / 'step5.ansi').read_bytes()
            row = lambda text: next(i for i, line in enumerate(final) if text in line)
            if (sum(l.count('Octium:') for l in final) != 1 or sum(l.count('```') for l in final) != 2 or
                    not row('Octium:') < row('USER_SENTINEL') < row('echo hello')):
                raise RuntimeError(f'user/assistant rows mismatch; artifacts: {root}')
            _, failed = check_roles('negative', whole, [
                (row('Octium:'), 'Octium:', 'text', 'panel_bg'), (row('```sh'), '```sh', 'text', 'panel_bg'),
                (row('USER_SENTINEL'), 'USER_SENTINEL', 'text', 'panel_bg'),
                (row('echo hello'), 'echo hello', 'code_text', 'transcript_bg')])
            if failed:
                raise RuntimeError(f'user text acquired assistant/code styling or lost its own: {failed}; artifacts: {root}')
        if args.markdown and PANELS:
            final = (result / 'step5.txt').read_text()
            rows = final.splitlines()
            if (final.count('A bold and link (https://x.test).') != 1 or final.count('echo hello') != 1 or
                    '**' in final or '```' in final or '[link]' in final):
                raise RuntimeError(f'styled Markdown duplicated, lost or shown literally; artifacts: {root}')
            if not (len(rows) == 25 and rows[0].startswith('Thread: ') and rows[18].startswith('What can I help with?') and
                    rows[24].startswith('Nav:')):
                raise RuntimeError(f'unexpected 80x25 thread geometry; artifacts: {root}')
            row = lambda text: next(i for i, r in enumerate(rows) if text in r)
            whole = (result / 'step5.ansi').read_bytes()
            _, failed = check_roles('markdown', whole, [
                (row('Title'), 'Title', 'md_heading', 'transcript_bg'), (row('A bold'), 'bold', 'md_bold', 'transcript_bg'),
                (row('A bold'), 'link', 'md_link_text', 'transcript_bg'), (row('echo hello'), 'echo hello', 'code_text', 'transcript_bg'),
                (0, 'Thread: ', 'header_text', 'header_bg'), (18, 'What can I help with?', 'status_text', 'status_bg'),
                (24, 'Nav:', 'nav_text', 'nav_bg')])
            if failed:
                raise RuntimeError(f'styled Markdown SGR mismatch: {failed}; artifacts: {root}')
            for step, height in ((11, 15), (12, 15), (13, 15), (14, 15), (15, 30), (16, 30)):
                text = (result / f'step{step}.txt').read_text()
                if len(text.splitlines()) != height or '**' in text:
                    raise RuntimeError(f'resize capture mismatch at step {step}; artifacts: {root}')
        if args.negative and not PANELS:
            final = (result / 'step5.txt').read_text().splitlines()
            whole = (result / 'step5.ansi').read_bytes()
            user_row = next(i for i, line in enumerate(final) if 'USER_SENTINEL' in line)
            fake_label = next(i for i, line in enumerate(final) if line.strip() == 'Octium:')
            assistant_rows = [i for i, line in enumerate(final) if line.strip() == 'Octium:']
            user_fence = next(i for i, line in enumerate(final) if line.strip() == '```sh')
            code_row = next(i for i, line in enumerate(final) if 'echo hello' in line)
            if user_row <= fake_label or len(assistant_rows) != 2 or user_fence > user_row:
                raise RuntimeError(f'user/assistant row order mismatch; artifacts: {root}')
            # The user's lines keep the text role; the real label and code keep theirs.
            _, failed = check_roles('negative', whole, [
                (user_row, 'USER_SENTINEL', 'text', None), (assistant_rows[0], 'Octium:', 'text', None),
                (user_fence, '```sh', 'text', None), (assistant_rows[1], 'Octium:', 'assistant_label', None),
                (code_row, 'echo hello', 'code_text', None)])
            if failed:
                raise RuntimeError(f'user text acquired assistant/code styling or lost its own: {failed}; artifacts: {root}')
        if args.markdown and not PANELS:
            final = (result / 'step5.txt').read_text()
            if final.count('Octium:') != 1 or final.count('echo hello') != 1:
                raise RuntimeError(f'streamed Markdown duplicated or lost; artifacts: {root}')
            rows = final.splitlines()
            ansi = (result / 'step5.ansi').read_bytes().splitlines()
            if not (len(rows) == 25 and rows[0].startswith('Thread: ') and
                    rows[18].startswith('What can I help with?') and rows[18].endswith('O₂') and rows[24].startswith('Nav:')):
                raise RuntimeError(f'unexpected 80x25 thread geometry; artifacts: {root}')
            if not (rows[7].startswith('A **bold**') and rows[8].strip() == '' and
                    rows[9].startswith('```sh') and rows[10].startswith('echo hello')):
                raise RuntimeError(f'Noctium message/code row mismatch; artifacts: {root}')
            if any(row.ljust(80)[79] in '▲▼│█' for row in rows[1:18]):
                raise RuntimeError(f'unexpected scrollbar for fitting 80x25 history; artifacts: {root}')
            whole = (result / 'step5.ansi').read_bytes()
            _, failed = check_roles('markdown', whole, [
                (next(i for i, r in enumerate(rows) if 'Octium:' in r), 'Octium:', 'assistant_label', None),
                (10, 'echo hello', 'code_text', None)])
            if failed:
                raise RuntimeError(f'assistant/code SGR mismatch: {failed}; artifacts: {root}')
            _, failed = check_roles('markdown', whole, [(0, 'Thread: ', 'header_text', 'header_bg'),
                                                        (18, 'What can I help with?', 'status_text', 'status_bg'),
                                                        (24, 'Nav:', 'nav_text', 'nav_bg')])
            if failed:
                raise RuntimeError(f'header/status background SGR mismatch: {failed}; artifacts: {root}')
            nav_report = []
            for step, row, width in ((6, 24, 80), (12, 14, 40)):
                expected = expected_navigation_prefix(width)
                actual = navigation_cells((result / f'step{step}.ansi').read_bytes(), row)[:len(expected)]
                if actual != expected:
                    raise RuntimeError(f'Noctium per-cell navigation colors differ at {width} columns; artifacts: {root}')
                nav_report.extend(f'{width}x{len(rows) if width == 80 else 15} ({x},{row}) {c} fg={fg} bg={bg} match' for x,(c,fg,bg) in enumerate(actual))
            # At 80 columns the History hints end in "Back:" (Back:ESC is clipped, as in noctium).
            for step, keys in ((6, ('i', 'w', 'n')), (7, ('ESC',))):
                cells = navigation_cells((result / f'step{step}.ansi').read_bytes(), 24)
                shortcut = (role_color('nav_key', 'fg'), role_color('nav_bg', 'bg'))
                text = ''.join(c for c, _, _ in cells)
                for key in keys:
                    label = {'i': 'FocusInput:', 'w': 'Workspace:', 'n': 'Rename:'}.get(key)
                    base = text.find(label + key) if label else text.rfind('ESC')
                    pos = base + len(label) if label and base >= 0 else base
                    if pos < 0 or any(cells[pos+j][1:] != shortcut for j in range(len(key))):
                        raise RuntimeError(f'focus shortcut {key} color mismatch at step {step}; artifacts: {root}')
            (result / 'navigation-cells.txt').write_text('\n'.join(nav_report) + '\n')
            initial = [row.split() for row in (result / 'step2.attrs').read_text().splitlines()]
            final_attrs = [row.split() for row in (result / 'step5.attrs').read_text().splitlines()]
            if not (initial[19][0].split('/')[1].split(':')[0] == '.' and
                    final_attrs[1][0].split('/')[1].split(':')[0] == '.' and b'\x1b[49m' in ansi[1]):
                raise RuntimeError(f'history/input terminal-default paper mismatch; artifacts: {root}')
            before = [row.split() for row in (result / 'step8.attrs').read_text().splitlines()]
            selected = [row.split() for row in (result / 'step9.attrs').read_text().splitlines()]
            if before[1][0] == selected[1][0] or 'D3D7CF' not in selected[1][0] or 'D3D7CF' not in selected[1][1]:
                raise RuntimeError(f'select-all first cells missing highlight; artifacts: {root}')
            unselected = [row.split() for row in (result / 'step10.attrs').read_text().splitlines()]
            if 'D3D7CF' in unselected[1][0] or before[1][0] != unselected[1][0]:
                raise RuntimeError(f'selection did not clear; artifacts: {root}')
            history = (result / 'step6.txt').read_text().splitlines()
            composer = (result / 'step7.txt').read_text().splitlines()
            if not ('Focus: transcript' in history[18] and 'FocusInput:i Workspace:w Rename:n' in history[24] and
                    'Focus: composer' in composer[18] and 'FocusHistory:ESC' in composer[24]):
                raise RuntimeError(f'focus transition wording mismatch; artifacts: {root}')
            for step, height in ((11, 15), (12, 15), (13, 15), (14, 15), (15, 30), (16, 30)):
                if len((result / f'step{step}.txt').read_text().splitlines()) != height:
                    raise RuntimeError(f'resize capture has wrong height at step {step}; artifacts: {root}')
            narrow = (result / 'step12.txt').read_text().splitlines()
            top = (result / 'step11.txt').read_text().splitlines()
            wide = (result / 'step16.txt').read_text().splitlines()
            if not (narrow[1].startswith('A **bold**') and narrow[3].startswith('```sh') and
                    narrow[4].startswith('echo hello') and wide[9].startswith('```sh') and
                    wide[10].startswith('echo hello')):
                raise RuntimeError(f'Noctium resize message/code row mismatch; artifacts: {root}')
            if [top[y][-1] for y in range(1, 8)] != list('▲█││││▼') or [narrow[y][-1] for y in range(1, 8)] != list('▲││││█▼'):
                raise RuntimeError(f'Noctium scrollbar glyph or thumb position mismatch; artifacts: {root}')
            selected_narrow = (result / 'step13.attrs').read_text()
            unselected_narrow = (result / 'step14.attrs').read_text()
            if 'D3D7CF' not in selected_narrow or selected_narrow == unselected_narrow:
                raise RuntimeError(f'40x15 selection change missing; artifacts: {root}')
        if args.start_flow:
            for path in sorted(result.iterdir()):
                if FAKE_KEY.encode() in path.read_bytes():
                    raise RuntimeError(f'fake key visible in {path.name}; artifacts: {root}')
            if (result / 'step8.txt').read_bytes().count(b'*' * len(FAKE_KEY)) != 1:
                raise RuntimeError(f'masked key row missing; artifacts: {root}')
            settings = (home / '.sweagent' / 'settings.yaml').read_text()
            if ((home / 'openrouter-apikey.txt').read_text() != FAKE_KEY or FAKE_KEY in settings or
                    '${file:~/openrouter-apikey.txt}' not in settings or 'openrouter.ai/api/v1' not in settings or
                    not re.search(r'^  model_name: "?anthropic/claude-haiku-4\.5"?$', settings, re.M)):
                raise RuntimeError(f'key not stored through the key file and AuthStore reference; artifacts: {root}')
            if 'threads' not in (home / '.sweagent' / 'sweagenttui.json').read_text():
                raise RuntimeError(f'"Don\'t show again" not saved; artifacts: {root}')
            report = []
            if COMPARE:
                cap = lambda stamp: args.captures / f'noctium-20261219-{stamp}.ansi'
                # (step, capture, popup rows, rows that must match exactly)
                cases = [('welcome', 0, '143653.173', range(23, 31), ()),
                         ('vendor', 1, '143803.339', range(23, 31), (23, 24, 25, 26, 27, 30)),
                         ('key', 5, '144644.039', range(24, 29), range(24, 29)),
                         ('required', 6, '143938.509', range(23, 30), range(23, 30)),
                         ('help', 10, '144951.240', range(20, 34), range(20, 34))]
                for name, step, stamp, rows, strict in cases:
                    if not cap(stamp).exists():
                        report.append(f'{name}: capture {stamp} missing'); continue
                    lines, failed = compare_with_capture(name, (result / f'step{step}.ansi').read_bytes(),
                                                         cap(stamp), rows, strict)
                    report.extend(lines)
                    if failed:
                        raise RuntimeError(f'{name} popup differs from capture {stamp} in rows {failed}; artifacts: {root}')
            else:
                report.append(NO_COMPARE)
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
        if args.thread_list:
            row = next(line for line in (result / f'step{len(steps) - 1}.txt').read_text().split('\n')
                       if line.rstrip().endswith('│ testi'))
            cells = row.split('│')
            if cells[3] == cells[5] or cells[3].strip() != 'Today 03:04pm':
                raise RuntimeError(f'Last Accessed did not move after open and return: {row!r}; artifacts: {root}')
            report = []
            if COMPARE:
                cap = lambda stamp: args.captures / f'noctium-20261219-{stamp}.ansi'
                hints = {0: 68, 4: 78, 10: 70}  # footer hint cells per step (without the version text)
                # (name, step, capture, rows, strict rows, columns)
                cases = [('empty list header', 0, '145318.288', (0,), (0,), None),
                         ('empty list footer hints', 0, '145318.288', (53,), (53,), range(hints[0])),
                         ('empty list footer', 0, '145318.288', (53,), (), None),
                         ('name popup', 1, '145420.887', range(24, 29), range(24, 29), None),
                         ('name typed', 2, '145436.901', range(24, 29), range(24, 29), None),
                         ('first-thread tips', 3, '145447.208', range(21, 33), range(21, 33), None),
                         ('one thread header', 4, '145524.576', (0,), (0,), None),
                         ('one thread row', 4, '145524.576', (1,), (1,), None),
                         ('one thread footer hints', 4, '145524.576', (53,), (53,), range(hints[4])),
                         ('one thread footer', 4, '145524.576', (53,), (), None),
                         ('search popup', 8, '150917.890', range(24, 29), range(24, 29), None),
                         ('search typed', 9, '150920.473', range(24, 29), range(24, 29), None),
                         ('filtered row', 10, '150948.171', (1,), (), None),
                         ('filtered row layout', 10, '150948.171', (1,), (1,), range(0, 23)),
                         ('search footer hints', 10, '150948.171', (53,), (53,), range(hints[10])),
                         ('search footer', 10, '150948.171', (53,), (), None),
                         ('configuration popup', 18, '150456.958', range(23, 31), range(23, 31), None)]
                for name, step, stamp, rows, strict, columns in cases:
                    if not cap(stamp).exists():
                        report.append(f'{name}: capture {stamp} missing'); continue
                    lines, failed = compare_with_capture(name, (result / f'step{step}.ansi').read_bytes(),
                                                         cap(stamp), rows, strict, columns, carry=True)
                    report.extend(lines)
                    if failed:
                        raise RuntimeError(f'{name} differs from capture {stamp} in rows {failed}; artifacts: {root}')
            else:
                report.append(NO_COMPARE)
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
        if args.config:
            for path in sorted(result.iterdir()):
                if FAKE_KEY.encode() in path.read_bytes() or b'sk-' in path.read_bytes():
                    raise RuntimeError(f'key-like text in {path.name}; artifacts: {root}')
            settings = (home / '.sweagent' / 'settings.yaml').read_text()
            setting = lambda name, value: re.search(r'^  %s: "?%s"?$' % (name, re.escape(value)), settings, re.M)
            if (not setting('model_name', 'openai/gpt-6-luna') or not setting('thinking_effort', '2') or
                    not setting('mode', 'yolo') or FAKE_KEY in settings):
                raise RuntimeError(f'model, effort or approval mode not saved: {settings!r}; artifacts: {root}')
            report = []
            failures = []
            if COMPARE:
                cap = lambda stamp: args.captures / f'noctium-20261219-{stamp}.ansi'
                cases = [(name, 4 + step, stamp, rows, strict, columns) for name, step, stamp, rows, strict, columns in CONFIG_CASES]
                for name, step, stamp, rows, strict, columns in cases:
                    if not cap(stamp).exists():
                        report.append(f'{name}: capture {stamp} missing'); continue
                    lines, failed = compare_with_capture(name, (result / f'step{step}.ansi').read_bytes(),
                                                         cap(stamp), rows, strict, columns, carry=True)
                    report.extend(lines)
                    if failed:
                        failures.append(f'{name} ({stamp}) rows {failed}')
            else:
                report.append(NO_COMPARE)
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
            if failures:
                raise RuntimeError('differs from the captures: ' + '; '.join(failures) + f'; artifacts: {root}')
        if args.noctium_flow:
            for path in sorted(result.iterdir()):
                if FAKE_KEY.encode() in path.read_bytes() or b'sk-' in path.read_bytes():
                    raise RuntimeError(f'key-like text in {path.name}; artifacts: {root}')
            settings = (home / '.sweagent' / 'settings.yaml').read_text()
            setting = lambda name, value: re.search(r'^  %s: "?%s"?$' % (name, re.escape(value)), settings, re.M)
            if ((home / 'openrouter-apikey.txt').read_text() != FAKE_KEY or FAKE_KEY in settings or
                    not setting('model_name', 'openai/gpt-6-luna') or not setting('thinking_effort', '2') or
                    not setting('mode', 'yolo')):
                raise RuntimeError(f'key, model, effort or approvals not saved: {settings!r}; artifacts: {root}')
            failures = []
            # Theme roles: the same cells under every theme, the expected values from --dump-theme.
            role_report = [f'## Theme roles ({THEME}; expected values from --dump-theme {THEME})']
            for step, checks in FLOW_ROLE_CHECKS:
                lines, failed = check_roles(f'step{step}', (result / f'step{step}.ansi').read_bytes(), checks)
                role_report.extend(lines); failures.extend(failed)
            foreign = foreign_colors(result)
            role_report.append(f'colors of all {len(steps)} screens that are not theme roles: ' +
                               (', '.join(f'{k} ({v})' for k, v in foreign.items()) or 'none'))
            failures.extend(f'color {k} in {v} is not a theme role' for k, v in foreign.items())
            report = [f'# --noctium-flow --theme {THEME}: {len(steps)} states at {WIDTH}x{HEIGHT}', '']
            if COMPARE:
                cap = lambda stamp: args.captures / f'noctium-20261219-{stamp}.ansi'
                table, detail, total = [], [], [0, 0]
                for name, step, stamp in FLOW_CAPTURES:
                    if not cap(stamp).exists():
                        table.append(f'| {name} | step{step} | {stamp} | missing | |'); continue
                    rows = screen_diffs((result / f'step{step}.ansi').read_bytes(), cap(stamp))
                    same = sum(1 for r in rows if r[1] == 'match')
                    total[0] += same; total[1] += len(rows)
                    reasons = []
                    for r in rows:
                        if r[1] == 'match': continue
                        why = flow_reason(name, r)
                        if why is None:
                            why = 'UNEXPLAINED'
                            failures.append(f'{name} ({stamp}) row {r[0]} {r[1]}')
                        reasons.append(why)
                        detail.append(f'{name} (step{step}, {stamp}) row {r[0]}: {r[1]} at col {r[4]}: {why}')
                        detail.append('  ours:    ' + r[2])
                        detail.append('  noctium: ' + r[3])
                        if r[1] == 'color-diff':
                            detail.append(f'  colors: ours fg/bg {r[5][0]}/{r[5][1]}, noctium {r[6][0]}/{r[6][1]}')
                    kinds = sorted(set(reasons), key=reasons.index)
                    table.append(f'| {name} | step{step} | {stamp} | {same}/{len(rows)} | {"; ".join(kinds)} |')
                report += ['## Summary: rows matching noctium cell by cell (text + SGR colors)', '',
                           '| screen | state | capture | rows | differences |', '| --- | --- | --- | --- | --- |'] + table
                report += ['', f'Total: {total[0]}/{total[1]} rows in {len(FLOW_CAPTURES)} screens', '',
                           '## Differences', ''] + detail
            else:
                report.append(NO_COMPARE)
            report += [''] + role_report
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
            if failures:
                raise RuntimeError('noctium flow: ' + '; '.join(failures[:12]) + f'; artifacts: {root}')
        if KILO:
            kilo_checks(result, steps, root, click_at)
        if KC:
            kilo_composer_checks(result, root, click_at)
        if args.tools:
            # The settings now hold yolo (approvals off), and the thread's commands ran in its workspace.
            if not re.search(r'mode:\s*"?yolo', (home / '.sweagent' / 'settings.yaml').read_text()):
                raise RuntimeError(f'approvals off was not saved; artifacts: {root}')
        if args.thread_view:
            for path in sorted(result.iterdir()):
                if b'sk-' in path.read_bytes():
                    raise RuntimeError(f'key-like text in {path.name}; artifacts: {root}')
            report = []
            if COMPARE:
                cap = lambda stamp: args.captures / f'noctium-20261219-{stamp}.ansi'
                # (name, step, capture, rows, strict rows, columns)
                cases = [('title', 6, '145627.197', (0,), (0,), None),
                         ('empty history', 6, '145627.197', range(1, 47), range(1, 47), None),
                         ('input bar', 6, '145627.197', (47,), (47,), None),
                         ('empty input', 6, '145627.197', range(48, 53), range(48, 53), None),
                         ('input focus footer hints', 6, '145627.197', (53,), (53,), range(59)),
                         ('input focus footer', 6, '145627.197', (53,), (), None),
                         ('tips popup', 5, '145557.806', range(16, 38), range(16, 38), None),
                         ('typed input', 7, '145636.530', range(47, 53), range(47, 53), None),
                         ('thread started popup', 8, '145706.421', range(21, 33), range(21, 33), None),
                         ('answer title', 10, '145725.685', (0,), (0,), None),
                         ('answer history', 10, '145725.685', range(1, 7), range(1, 7), None),
                         ('answer input bar', 10, '145725.685', (47,), (47,), None),
                         ('answer footer hints and tokens', 10, '145725.685', (53,), (53,), range(86)),
                         ('answer footer', 10, '145725.685', (53,), (), None),
                         ('busy input bar', 9, '145801.195', (47,), (), None),
                         ('busy input bar layout', 9, '145801.195', (47,), (47,), range(15)),
                         ('busy input bar right', 9, '145801.195', (47,), (47,), range(78, 104)),
                         ('running commands popup', 12, '145803.858', range(21, 33), (21, 22, 23, 25, 29, 30, 31, 32), None),
                         ('history focus footer hints', 14, '150238.459', (53,), (53,), range(86)),
                         ('history focus footer', 14, '150238.459', (53,), (), None),
                         ('workspace intro popup', 18, '150241.036', range(21, 33), (22, 23, 25, 29, 30, 31, 32), None),
                         ('workspace chooser popup', 19, '150329.890', range(22, 32), (22, 23, 25, 26, 27, 28, 29, 30, 31), None)]
                failures = []
                for name, step, stamp, rows, strict, columns in cases:
                    if not cap(stamp).exists():
                        report.append(f'{name}: capture {stamp} missing'); continue
                    lines, failed = compare_with_capture(name, (result / f'step{step}.ansi').read_bytes(),
                                                         cap(stamp), rows, strict, columns, carry=True)
                    report.extend(lines)
                    if failed:
                        failures.append(f'{name} ({stamp}) rows {failed}')
            else:
                report.append(NO_COMPARE)
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
            if COMPARE and failures:
                raise RuntimeError('differs from the captures: ' + '; '.join(failures) + f'; artifacts: {root}')
        if args.viewport:
            final_view = (result / 'step4.txt').read_text()
            if final_view.count('History line 39') != 1:
                raise RuntimeError(f'completed streamed snapshot was duplicated or lost; artifacts: {root}')
        if args.sessions:
            captures = [(result / f'step{n}.txt').read_text() for n in range(len(steps))]
            first = next((text for text in captures if 'Session 1 answer' in text), '')
            second = next((text for text in captures if 'Session 2 answer' in text), '')
            if first.count('Session 1 answer') != 1 or second.count('Session 2 answer') != 1:
                raise RuntimeError(f'stream/snapshot final answer was duplicated or lost; artifacts: {root}')
        # The thread list quits with ESC, as in noctium (F10 is an alias).
        tmux(sock, 'send-keys', '-t', 'probe', 'Escape' if args.thread_list or args.thread_view or args.config or args.tools or
             args.noctium_flow or KC or SA else 'F10')
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and not (work / 'exit-code').exists():
            time.sleep(.1)
        expected_exit = '0 0 0' if args.start_flow else '0'
        if not (work / 'exit-code').exists() or (work / 'exit-code').read_text().strip() != expected_exit:
            raise RuntimeError('replay did not exit successfully')
        if args.viewport:
            deadline = time.monotonic() + 2
            while time.monotonic() < deadline:
                raw = (work / 'terminal.raw').read_bytes() if (work / 'terminal.raw').exists() else b''
                if b'VIEWPORT_TEARDOWN_PASS' in raw:
                    break
                time.sleep(.05)
            else:
                raise RuntimeError(f'missing post-close callback guard confirmation; artifacts: {root}')
            (result / 'teardown.txt').write_text('queued callback did not run after close\n')
        if KILO:
            kilo_exit_summary(sock, work, result, root, launch)
        if SA:
            session_actions_checks(result, steps)
        (result / 'exit.txt').write_text('0\n')
    finally:
        subprocess.run(['tmux', '-L', sock, 'kill-server'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

left, right = root / 'replay-1', root / 'replay-2'
a = {p.name: p.read_bytes() for p in left.iterdir()}
b = {p.name: p.read_bytes() for p in right.iterdir()}
if a != b:
    raise SystemExit('Replay mismatch: ' + ', '.join(sorted(k for k in a.keys() | b.keys() if a.get(k) != b.get(k))) + f' ({root})')
print(f'PASS: {WIDTH}x{HEIGHT}, {len(steps)} states, {len(a)} files per replay, byte-identical; {root}')
