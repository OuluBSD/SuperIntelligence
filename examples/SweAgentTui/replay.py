#!/usr/bin/env python3
"""Capture two deterministic fake-agent terminal interactions in private tmux servers."""
import argparse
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
parser.add_argument('--captures', type=Path, default=Path.home() / 'noctium-captures',
                    help='noctium reference captures for --start-flow (skipped if missing)')
args = parser.parse_args()
if sum((args.sessions, args.viewport, args.markdown, args.negative, args.start_flow, args.thread_list,
        args.thread_view, args.config, args.tools)) > 1:
    parser.error('--sessions, --viewport, --markdown, --negative, --start-flow, --thread-list, --thread-view, '
                 '--config and --tools are separate cases')
WIDE = args.start_flow or args.thread_list or args.thread_view or args.config or args.tools
WIDTH, HEIGHT = (104, 54) if WIDE else (80, 25)
# A fake key: it must never appear on screen or in any capture.
FAKE_KEY = 'sk-or-v1-FAKE-replay-0123456789abcdef'
binary = args.binary.resolve(strict=True)
root = Path(tempfile.mkdtemp(prefix='sweagent-tui-replay-'))
# The thread view replay starts in a git repository that both runs share, so the
# detected path (and the linked workspace in the title) is the same in both trees.
repo = root / 'repo'
if args.thread_view:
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


def navigation_cells(ansi_line):
    # Noctium's saved cyan-row reference uses SGR 30 for labels, 31 for
    # shortcut cells and 46 for paper. Start with the inherited row colors.
    text = ansi_line.decode('utf-8')
    fg, bg, cells = 30, 46, []
    for part in re.split(r'(\x1b\[[0-9;]*m)', text):
        if part.startswith('\x1b['):
            for value in (int(x or '0') for x in part[2:-1].split(';')):
                if value in (30, 31, 39): fg = value
                elif value in (46, 49): bg = value
                elif value == 0: fg, bg = 39, 49
        else:
            cells.extend((c, fg, bg) for c in part)
    return cells


def expected_navigation_prefix(width):
    # From the matched Noctium focus-history capture; truncate at pane edge.
    segments = [('Nav:', 30), ('↑', 31), ('/', 30), ('↓', 31), ('/', 30),
                ('→', 31), ('/', 30), ('←', 31), ('/', 30), ('PgUp', 31),
                ('/', 30), ('PgDn', 31), ('/', 30), ('Home', 31), ('/', 30),
                ('End', 31), (' Send:', 30), ('Ctrl-d', 31)]
    return [(c, fg, 46) for value, fg in segments for c in value][:width]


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
    # Name of the thread row painted with the noctium cursor paper (SGR 46).
    for cells in screen_cells(ansi.decode('utf-8'))[1:HEIGHT - 1]:
        text = ''.join(c for c, _, _ in cells)
        at = text.rfind('│ ')
        if at >= 0 and text.startswith('│') and len(cells) > at + 2 and cells[at + 2][2] == 46:
            return text[at + 2:].rstrip()
    return None


def tmux(sock, *args):
    return subprocess.check_output(['tmux', '-L', sock, *args], stderr=subprocess.PIPE)


def wait_state(sock, dump, marker, selected=None):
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
        if (marker in screen and marker in text and state == last and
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


for run in (1, 2):
    result = root / f'replay-{run}'
    result.mkdir()
    work = root / f'work-{run}'
    dump = work / 'dump'
    home = work / 'home'
    dump.mkdir(parents=True)
    home.mkdir()
    if not (args.start_flow or args.thread_view):
        (home / '.sweagent').mkdir()
        dismissed = THREAD_VIEW_HELP + (['first-thread', 'threads'] if args.config or args.tools else [])
        if args.tools:  # the tools replay shows "Running commands:" before the first approval
            dismissed.remove('running-commands')
        (home / '.sweagent' / 'sweagenttui.json').write_text('{"dismissed_help":%s}' % str(dismissed).replace("'", '"'))
    if args.start_flow or args.config:
        (home / 'openrouter-models.txt').write_text('\n'.join(MODELS) + '\n')
    if args.config:
        # The captured state: OpenRouter with a key and openai/gpt-6.1-terra. Effort and
        # approvals keep SweAgent's defaults (default, on), so the walk changes them.
        key = home / 'openrouter-apikey.txt'
        key.write_text(FAKE_KEY)
        key.chmod(0o600)
        (home / '.sweagent' / 'settings.yaml').write_text(
            'agent:\n  provider_endpoint: "https://openrouter.ai/api/v1/chat/completions"\n'
            '  api_key: "${file:~/openrouter-apikey.txt}"\n  model_name: "openai/gpt-6.1-terra"\n')
    # The tools replay's session workspace: the same folder in both runs (the approval
    # popup shows it); the app deletes it when it exits.
    tools_work = root / 'tools-work'
    if args.tools:
        tools_work.mkdir(exist_ok=True)
    sock = f'sweagent-replay-{os.getpid()}-{run}'
    try:
        # UPP_TUI_STRICT_FONTS=0: since BazaarCore 1740fc6 a font that is not
        # exactly one cell high paints as error graphics; the app's DocEdit and
        # Label fonts are snapped to cell text instead, as before that commit.
        # Each start-flow launch dumps to its own folder, so a step can only
        # match the screen of the launch it waits for.
        launch_dump = lambda n: dump / str(n) if args.start_flow else dump
        # TZ=UTC: thread times are local times of a fixed fake clock.
        launch = lambda n: ('env TERM=xterm-256color TZ=UTC UPP_TUI_STRICT_FONTS=0 HOME=' +
                  shlex.quote(str(home)) + (' SWEAGENT_STYLE_NEGATIVE=1' if args.negative else '') +
                  (' SWEAGENT_WORKSPACE=' + shlex.quote(str(tools_work)) if args.tools else '') + ' UPP_TUI_DUMP_INTERVAL=50 UPP_TUI_DUMP_DIR=' +
                  shlex.quote(str(launch_dump(n))) + ' ' + shlex.quote(str(binary)) +
                  (' --start-flow-replay' if args.start_flow else ' --tools-replay' if args.tools else ' --thread-view-replay' if args.thread_view else ' --markdown-replay' if args.markdown or args.negative else ' --viewport-replay' if args.viewport else ' --sessions-replay' if args.sessions or args.thread_list or args.config else ' --replay'))
        if args.start_flow:
            # First start (no key), then a start with the stored key (help only),
            # then a start after "Don't show again" (session list directly).
            for n in (1, 2, 3):
                launch_dump(n).mkdir()
            command = ('cd ' + shlex.quote(str(work)) + ' && ' + launch(1) + '; a=$?; ' + launch(2) + '; b=$?; ' + launch(3) +
                       '; printf "%s %s %s\\n" "$a" "$b" "$?" >' + shlex.quote(str(work / 'exit-code')))
        else:
            command = ('cd ' + shlex.quote(str(repo if args.thread_view else work)) + ' && ' + launch(1) +
                       '; printf "%s\\n" "$?" >' + shlex.quote(str(work / 'exit-code')))
        tmux(sock, 'new-session', '-d', '-s', 'keeper', '-x', str(WIDTH), '-y', str(HEIGHT), 'sleep 60')
        tmux(sock, 'set-option', '-g', 'status', 'off')
        tmux(sock, 'set-option', '-g', 'window-size', 'manual')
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
                ('F4', b'Quit:ESC', (('done', 'Session 1'),), ()),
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
                ('F4', b'Quit:ESC', (('done', 'Session 1'), ('idle', 'Session 2')), (), 'Session 1'),
                ('F8', b'Session 2', (), (), 'Session 2'),
                ('F11', b'waiting', (('waiting', 'Session 2'),), (b'Session 1 answer',), 'Session 2'),
                ('F3', b'SESSION Session 2 running', (b'Prompt Session 2',), (b'Session 1 answer',)),
                ('F6', b'SESSION Session 2 completed', (b'Session 2 answer',), (b'Session 1 answer',)),
                ('F9', b'SESSION Session 2 failed', (b'Trigger fake failure',), (b'Session 1 answer',)),
                ('F4', b'Quit:ESC', (('done', 'Session 1'), ('failed', 'Session 2')), (), 'Session 2'),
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
            name_box = b'Enter new thread name (ESC to cancel):'
            tips = b'This is the thread view:'
            title = b'Thread: testi | workspace: (not configured)'
            tokens1 = b'[tokens:{in:2.23K out:12}]'
            tokens2 = b'[tokens:{in:6.70K out:36}]'
            answer2 = b"I couldn't run `ls`: tools are not enabled in this build yet."
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('n', name_box, (), ()),
                ('TEXT:testi', name_box, (b'testi',), ()),
                ('Enter', b"You've made your first thread.", (), (), 'testi'),
                ('Enter', b'Archive:a', (('idle', 'testi'),), (b"You've made",), 'testi'),
                # 5: open the thread: title bar and the tips popup.
                ('Enter', tips, (title, b'What can I help with?', b'FocusHistory:ESC'), (b'Thread#',)),
                # 6: OK: the empty thread view.
                ('Enter', b'FocusHistory:ESC', (title, b'What can I help with?'), (tips, b'tokens')),
                ('TEXT:hello world!', b'hello world!', (b'What can I help with?',), ()),
                # 8: Ctrl-D sends; the text stays in the input pane while the popup shows.
                ('C-d', b'Thread started.', (b'hello world!',), ()),
                # 9: OK: the held fake provider is thinking.
                ('Enter', b'Thinking(0s)...', (b'You:', b'hello world!', b'[time:0s req:1 tools:0]'), (b'Thread started.',)),
                # 10: F6 releases the fake provider: the answer and the token counter.
                ('F6', tokens1, (b'Octium:', b'Hello world! How can I help?', b'What can I help with?'), (b'Thinking',)),
                ('TEXT:Please run ls in shell', b'Please run ls in shell', (), ()),
                # 12: the fake tool call shows the first-time "Running commands:" popup.
                ('C-d', b'Running commands:', (b'without a sandbox',), (b'Thread started.',)),
                ('Enter', answer2, (tokens2, b'Tool call shell'), (b'Running commands:',)),
                # 14: Esc: History focus and its footer.
                # The counter is clipped at the right edge, as in noctium (150238.459).
            ('Escape', b'Rename:n', (b'FocusInput:i Workspace:w Rename:n Back:ESC [tokens:{in:6.70K',), (b'FocusHistory',)),
                ('n', name_box, (b'testi',), ()),
                ('TEXT:renamed', name_box, (b'renamed',), ()),
                ('Enter', b'Thread: renamed | workspace: (not configured)', (), (name_box,)),
                # 18: w: the workspace intro, then the repository chooser.
                ('w', b'Workspace intro:', (b'no clone, no sandbox',), ()),
                ('Enter', b'A git repository was detected', (str(repo).encode(), b'Yes, use it', b'No, choose another'), ()),
                ('Enter', b'Thread: renamed | workspace: ' + str(repo).encode(), (), (b'A git repository',)),
                ('Escape', b'Quit:ESC', (('done', 'renamed'),), (b'Thread: renamed',), 'renamed'),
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
                ('Escape', b'Quit:ESC', (('done', 'tools'),), (b'Thread: tools',), 'tools'),
                # 14: Security: Require approvals off (AgentConfig::mode yolo) applies to the thread.
                ('c', b'Configuration:', menu, ()),
                ('Down', b'Configuration:', (), ()),
                ('Down', b'Configuration:', (), ()),
                ('Enter', b'Security:', (b'Require approvals for running shell commands [on]',), ()),
                ('Enter', b'Require approvals for running shell commands [off]', (), ()),
                ('Escape', b'Configuration:', menu, (b'Security:',)),
                ('Escape', b'Quit:ESC', (('done', 'tools'),), (b'Configuration:',), 'tools'),
                # 21: the thread reopens with the History focus it was left with; i: Input.
                ('Enter', b'Rename:n', (b'The command was denied.',), (b'Thread#',)),
                ('i', b'FocusHistory:ESC', (), ()),
                ('TEXT:Please run it without asking', b'Please run it without asking', (), ()),
                # 24: no popup: the command runs at once.
                ('C-d', b'Command output: hello from shell 3', (b'Tool result [tools-call-3]: hello from shell 3',), (ask,)),
                ('Escape', b'Rename:n', (), ()),
                ('Escape', b'Quit:ESC', (('done', 'tools'),), (b'Thread: tools',), 'tools'),
            ]
        elif args.config:
            name_box = b'Enter new thread name (ESC to cancel):'
            menu = (b'LLM config', b'Preferences', b'Security', b'Back')
            prefs = b'Preferences:'
            steps = [
                (None, b'Quit:ESC', (b'Thread#',), ()),
                ('n', name_box, (), ()),
                ('TEXT:testi', name_box, (b'testi',), ()),
                ('Enter', b'Archive:a', (('idle', 'testi'),), (name_box,), 'testi'),
                # 4: c: Configuration; Enter: LLM config with the current values.
                ('c', b'Configuration:', menu, ()),
                ('Enter', b'LLM config:', (b'Vendor [openrouter]', b'Model [openai/gpt-6.1-terra]', b'API key [set]'), ()),
                ('Down', b'LLM config:', (), ()),
                # 7: the tall model chooser; Up wraps to the end of the list.
                ('Enter', b'Choose a OpenRouter model:', (b'anthropic/claude-haiku-4.5', b'openai/gpt-5.3-chat'), (b'x-ai/grok-4',)),
                ('Up', b'x-ai/grok-4', (b'openai/gpt-6.1-terra*', b'google/gemini-3.1-pro-preview'), (b'anthropic/',)),
                ('Up', b'x-ai/grok-4', (), ()),
                # 10: type-to-search: "luna" leaves the two luna models.
                ('TEXT:luna', b'Search: luna', (b'openai/gpt-5.6-luna', b'openai/gpt-6-luna'), (b'x-ai/grok-4', b'terra')),
                ('Down', b'Search: luna', (), ()),
                ('Enter', b'Model [openai/gpt-6-luna]', (b'Vendor [openrouter]',), (b'Choose a',)),
                ('Up', b'Model [openai/gpt-6-luna]', (), ()),
                ('Enter', b'Configuration:', menu, (b'LLM config:',)),
                ('Down', b'Configuration:', (), ()),
                # 16: Preferences, the yes/no question (No is the current value) and the effort popup.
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
                # 27: Security; Enter toggles the approvals row (SweAgent's default: on).
                ('Enter', b'Security:', (b'Require approvals for running shell commands [on]',
                                         b'Enable audit logging (logs prompts/tool use) [on]'), ()),
                ('Enter', b'Require approvals for running shell commands [off]', (), ()),
                ('Up', b'Security:', (), ()),
                ('Enter', b'Configuration:', menu, (b'Security:',)),
                ('Up', b'Configuration:', (), ()),
                ('Enter', b'Quit:ESC', (('idle', 'testi'),), (b'Configuration:',), 'testi'),
            ]
        else:
            steps = [
                (None, b'Replay ready:', (b' Run the fake tool\n', b' and return its result.\n'), ()),
                ('F5', b'Completed.', (b' Thinking:\n', b' Tool result [smoke-call]:\n',
                                       b' fake tool observation\n', b' Assistant:\n', b' Fake run completed.\n'), ()),
            ]
        current = 1
        for step, (key, marker, required, absent, *selected) in enumerate(steps):
            if args.start_flow and key == 'F10':
                current += 1 # F10 ends this launch; the next one starts
            if key:
                if key == 'TAB-SEND':
                    tmux(sock, 'send-keys', '-t', 'probe', 'Tab')
                    wait_state(sock, dump, b'Composer tab inserted')
                    tmux(sock, 'send-keys', '-t', 'probe', 'C-d')
                elif key.startswith('RESIZE:'):
                    width, height = key.removeprefix('RESIZE:').split('x')
                    tmux(sock, 'resize-window', '-t', 'probe', '-x', width, '-y', height)
                    size = tmux(sock, 'display-message', '-p', '-t', 'probe', '#{pane_width}x#{pane_height}').strip()
                    if size != f'{width}x{height}'.encode():
                        raise RuntimeError(f'resize geometry mismatch: {size!r}; artifacts: {root}')
                elif key.startswith('TEXT:'):
                    tmux(sock, 'send-keys', '-t', 'probe', '-l', key[5:])
                else:
                    tmux(sock, 'send-keys', '-t', 'probe', key)
            state = wait_state(sock, launch_dump(current), marker, selected[0] if selected else None)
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
        if args.negative:
            final = (result / 'step5.txt').read_text().splitlines()
            ansi = (result / 'step5.ansi').read_bytes().splitlines()
            user_row = next(i for i, line in enumerate(final) if 'USER_SENTINEL' in line)
            fake_label = next(i for i, line in enumerate(final) if line.strip() == 'Octium:')
            if user_row <= fake_label or b'\x1b[34m' in ansi[user_row] or b'\x1b[94m' in ansi[user_row] or b'\x1b[3m' in ansi[user_row]:
                raise RuntimeError(f'user text acquired assistant/code styling; artifacts: {root}')
            assistant_rows = [i for i, line in enumerate(final) if line.strip() == 'Octium:']
            if len(assistant_rows) != 2 or b'\x1b[34m' in ansi[assistant_rows[0]] or b'\x1b[34m' not in ansi[assistant_rows[1]]:
                raise RuntimeError(f'user role-label impersonation; artifacts: {root}')
            user_fence = next(i for i, line in enumerate(final) if line.strip() == '```sh')
            if user_fence > user_row or any(code in ansi[user_fence] for code in (b'\x1b[34m', b'\x1b[94m', b'\x1b[3m')):
                raise RuntimeError(f'user fence acquired assistant/code styling; artifacts: {root}')
            code = next(line for line in ansi if b'echo hello' in line)
            if b'\x1b[3m' not in code or b'\x1b[94m' not in code:
                raise RuntimeError(f'assistant code styling missing; artifacts: {root}')
        if args.markdown:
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
            assistant = next((line for line in ansi if b'Octium:' in line), b'')
            code = next((line for line in ansi if b'echo hello' in line), b'')
            if b'\x1b[34m' not in assistant or b'\x1b[3m' not in code or b'\x1b[94m' not in code:
                raise RuntimeError(f'assistant/code SGR mismatch; artifacts: {root}')
            if b'\x1b[42m' not in ansi[0] or b'\x1b[46m' not in ansi[18] or b'\x1b[46m' not in ansi[24]:
                raise RuntimeError(f'header/status background SGR mismatch; artifacts: {root}')
            nav_report = []
            for step, row, width in ((6, 24, 80), (12, 14, 40)):
                nav = (result / f'step{step}.ansi').read_bytes().splitlines()[row]
                expected = expected_navigation_prefix(width)
                actual = navigation_cells(nav)[:len(expected)]
                if actual != expected:
                    raise RuntimeError(f'Noctium per-cell navigation colors differ at {width} columns; artifacts: {root}')
                nav_report.extend(f'{width}x{len(rows) if width == 80 else 15} ({x},{row}) {c} fg={fg} bg={bg} match' for x,(c,fg,bg) in enumerate(actual))
            # At 80 columns the History hints end in "Back:" (Back:ESC is clipped, as in noctium).
            for step, keys in ((6, ('i', 'w', 'n')), (7, ('ESC',))):
                cells = navigation_cells((result / f'step{step}.ansi').read_bytes().splitlines()[24])
                text = ''.join(c for c, _, _ in cells)
                for key in keys:
                    label = {'i': 'FocusInput:', 'w': 'Workspace:', 'n': 'Rename:'}.get(key)
                    base = text.find(label + key) if label else text.rfind('ESC')
                    pos = base + len(label) if label and base >= 0 else base
                    if pos < 0 or any(cells[pos+j][1:] != (31, 46) for j in range(len(key))):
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
            if args.captures.is_dir():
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
                report.append(f'captures not found at {args.captures}; comparison skipped')
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
        if args.thread_list:
            row = next(line for line in (result / f'step{len(steps) - 1}.txt').read_text().split('\n')
                       if line.rstrip().endswith('│ testi'))
            cells = row.split('│')
            if cells[3] == cells[5] or cells[3].strip() != 'Today 03:04pm':
                raise RuntimeError(f'Last Accessed did not move after open and return: {row!r}; artifacts: {root}')
            report = []
            if args.captures.is_dir():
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
                report.append(f'captures not found at {args.captures}; comparison skipped')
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
            if args.captures.is_dir():
                cap = lambda stamp: args.captures / f'noctium-20261219-{stamp}.ansi'
                menu_rows, chooser_rows = range(23, 31), range(2, 53)
                prefs_rows = range(21, 33)
                not25 = [y for y in prefs_rows if y != 25]
                # (name, step, capture, rows, strict rows, columns)
                cases = [('configuration', 4, '150456.958', menu_rows, menu_rows, None),
                         ('llm config', 5, '150514.968', menu_rows, menu_rows, None),
                         ('model chooser', 7, '150536.201', chooser_rows, chooser_rows, None),
                         ('model chooser top border', 7, '150536.201', (1,), (), range(30, 73)),
                         ('model chooser wrapped to the end', 8, '150620.467', chooser_rows, chooser_rows, None),
                         ('model chooser up', 9, '150621.514', chooser_rows, chooser_rows, None),
                         ('llm config new model', 12, '150622.579', menu_rows, menu_rows, None),
                         ('configuration after back', 14, '150645.784', menu_rows, menu_rows, None),
                         ('configuration preferences focused', 15, '150646.312', menu_rows, menu_rows, None),
                         ('preferences', 16, '150656.116', prefs_rows, not25, None),
                         ('summarize question', 17, '150741.436', range(2, 52), range(2, 52), None),
                         ('preferences after no', 18, '150759.887', prefs_rows, not25, None),
                         ('preferences effort focused', 19, '150806.566', prefs_rows, not25, None),
                         ('effort popup', 20, '150807.093', range(23, 30), range(23, 30), None),
                         ('effort medium focused', 21, '150837.344', range(23, 30), range(23, 30), None),
                         ('preferences after medium', 22, '150838.380', prefs_rows, prefs_rows, None),
                         ('preferences back focused', 23, '150841.464', prefs_rows, prefs_rows, None),
                         ('configuration from preferences', 24, '150841.985', menu_rows, menu_rows, None),
                         ('configuration preferences', 25, '150842.506', menu_rows, menu_rows, None),
                         ('configuration security focused', 26, '150843.028', menu_rows, menu_rows, None),
                         ('security default', 27, '150843.549', range(23, 30), (23, 24, 25, 27, 28, 29), None),
                         ('security approvals off', 28, '150843.549', range(23, 30), range(23, 30), None)]
                for name, step, stamp, rows, strict, columns in cases:
                    if not cap(stamp).exists():
                        report.append(f'{name}: capture {stamp} missing'); continue
                    lines, failed = compare_with_capture(name, (result / f'step{step}.ansi').read_bytes(),
                                                         cap(stamp), rows, strict, columns, carry=True)
                    report.extend(lines)
                    if failed:
                        failures.append(f'{name} ({stamp}) rows {failed}')
            else:
                report.append(f'captures not found at {args.captures}; comparison skipped')
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
            if failures:
                raise RuntimeError('differs from the captures: ' + '; '.join(failures) + f'; artifacts: {root}')
        if args.tools:
            # The settings now hold yolo (approvals off), and the thread's commands ran in its workspace.
            if not re.search(r'mode:\s*"?yolo', (home / '.sweagent' / 'settings.yaml').read_text()):
                raise RuntimeError(f'approvals off was not saved; artifacts: {root}')
        if args.thread_view:
            for path in sorted(result.iterdir()):
                if b'sk-' in path.read_bytes():
                    raise RuntimeError(f'key-like text in {path.name}; artifacts: {root}')
            report = []
            if args.captures.is_dir():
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
                report.append(f'captures not found at {args.captures}; comparison skipped')
            (result / 'capture-compare.txt').write_text('\n'.join(report) + '\n')
            if args.captures.is_dir() and failures:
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
        tmux(sock, 'send-keys', '-t', 'probe', 'Escape' if args.thread_list or args.thread_view or args.config or args.tools else 'F10')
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
        (result / 'exit.txt').write_text('0\n')
    finally:
        subprocess.run(['tmux', '-L', sock, 'kill-server'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

left, right = root / 'replay-1', root / 'replay-2'
a = {p.name: p.read_bytes() for p in left.iterdir()}
b = {p.name: p.read_bytes() for p in right.iterdir()}
if a != b:
    raise SystemExit('Replay mismatch: ' + ', '.join(sorted(k for k in a.keys() | b.keys() if a.get(k) != b.get(k))) + f' ({root})')
print(f'PASS: {WIDTH}x{HEIGHT}, {len(steps)} states, {len(a)} files per replay, byte-identical; {root}')
