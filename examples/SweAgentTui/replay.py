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
parser.add_argument('--captures', type=Path, default=Path.home() / 'noctium-captures',
                    help='noctium reference captures for --start-flow (skipped if missing)')
args = parser.parse_args()
if sum((args.sessions, args.viewport, args.markdown, args.negative, args.start_flow)) > 1:
    parser.error('--sessions, --viewport, --markdown, --negative and --start-flow are separate cases')
WIDTH, HEIGHT = (104, 54) if args.start_flow else (80, 25)
# A fake key: it must never appear on screen or in any capture.
FAKE_KEY = 'sk-or-v1-FAKE-replay-0123456789abcdef'
binary = args.binary.resolve(strict=True)
root = Path(tempfile.mkdtemp(prefix='sweagent-tui-replay-'))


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


def sgr_cells(ansi_row):
    # (char, fg, bg) per cell from one tmux 'capture-pane -e' row; tabs expand to 8.
    fg, bg, cells = 39, 49, []
    for part in re.split(r'(\x1b\[[0-9;]*m)', ansi_row):
        if part.startswith('\x1b['):
            for value in (int(x or '0') for x in part[2:-1].split(';')):
                if value == 0: fg, bg = 39, 49
                elif 30 <= value <= 39 or 90 <= value <= 97: fg = value
                elif 40 <= value <= 49 or 100 <= value <= 107: bg = value
        else:
            for c in part:
                if c == '\t':
                    cells.extend((' ', fg, bg) for _ in range(8 - len(cells) % 8))
                else:
                    cells.append((c, fg, bg))
    return cells


def compare_with_capture(name, ours, capture, rows, strict_rows):
    # Per-cell text and SGR colors of the popup rows against a noctium capture.
    theirs = capture.read_text(encoding='utf-8', errors='replace').split('\n')
    mine = ours.decode('utf-8').split('\n')
    report, failed = [], []
    for y in rows:
        a = sgr_cells(mine[y] if y < len(mine) else '')
        b = sgr_cells(theirs[y] if y < len(theirs) else '')
        a = a + [(' ', 39, 49)] * (WIDTH - len(a)); b = b + [(' ', 39, 49)] * (WIDTH - len(b))
        text = ''.join(c for c, _, _ in a[:WIDTH]) == ''.join(c for c, _, _ in b[:WIDTH])
        color = [x[1:] for x in a[:WIDTH]] == [x[1:] for x in b[:WIDTH]]
        state = 'match' if text and color else ('text-diff' if not text else 'color-diff')
        report.append(f'{name} row {y}: {state}')
        if state != 'match':
            report.append('  ours:    ' + ''.join(c for c, _, _ in a[:WIDTH]).rstrip())
            report.append('  noctium: ' + ''.join(c for c, _, _ in b[:WIDTH]).rstrip())
            if y in strict_rows: failed.append(y)
    return report, failed


def tmux(sock, *args):
    return subprocess.check_output(['tmux', '-L', sock, *args], stderr=subprocess.PIPE)


def wait_state(sock, dump, marker):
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
        if marker in screen and marker in text and state == last:
            stable += 1
            if stable >= 3:
                return state
        else:
            stable = 0
        last = state
        time.sleep(.1)
    visible = last[0].decode(errors='replace') if last else '<no capture>'
    raise RuntimeError(f'timed out waiting for {marker!r}; last pane: {visible!r}')


for run in (1, 2):
    result = root / f'replay-{run}'
    result.mkdir()
    work = root / f'work-{run}'
    dump = work / 'dump'
    home = work / 'home'
    dump.mkdir(parents=True)
    home.mkdir()
    sock = f'sweagent-replay-{os.getpid()}-{run}'
    try:
        # UPP_TUI_STRICT_FONTS=0: since BazaarCore 1740fc6 a font that is not
        # exactly one cell high paints as error graphics; the app's DocEdit and
        # Label fonts are snapped to cell text instead, as before that commit.
        # Each start-flow launch dumps to its own folder, so a step can only
        # match the screen of the launch it waits for.
        launch_dump = lambda n: dump / str(n) if args.start_flow else dump
        launch = lambda n: ('env TERM=xterm-256color UPP_TUI_STRICT_FONTS=0 HOME=' +
                  shlex.quote(str(home)) + (' SWEAGENT_STYLE_NEGATIVE=1' if args.negative else '') + ' UPP_TUI_DUMP_INTERVAL=50 UPP_TUI_DUMP_DIR=' +
                  shlex.quote(str(launch_dump(n))) + ' ' + shlex.quote(str(binary)) +
                  (' --start-flow-replay' if args.start_flow else ' --markdown-replay' if args.markdown or args.negative else ' --viewport-replay' if args.viewport else ' --sessions-replay' if args.sessions else ' --replay'))
        if args.start_flow:
            # First start (no key), then a start with the stored key (help only),
            # then a start after "Don't show again" (session list directly).
            for n in (1, 2, 3):
                launch_dump(n).mkdir()
            command = ('cd ' + shlex.quote(str(work)) + ' && ' + launch(1) + '; a=$?; ' + launch(2) + '; b=$?; ' + launch(3) +
                       '; printf "%s %s %s\\n" "$a" "$b" "$?" >' + shlex.quote(str(work / 'exit-code')))
        else:
            command = ('cd ' + shlex.quote(str(work)) + ' && ' + launch(1) +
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
                (None, b'Welcome to SweAgent.', (b'Continue', b'Quit'), (b'Sessions',)),
                ('Enter', b'Choose an LLM vendor:', (b'Anthropic', b'Google', b'OpenAI', b'OpenRouter*'), (b'Welcome',)),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Down', b'Choose an LLM vendor:', (), ()),
                ('Enter', b'Enter your OpenRouter API key (ESC to cancel):', (b'Please visit https://openrouter.ai/keys',), ()),
                ('Escape', b'An API key is required to continue.', (b'Enter API key', b'Change vendor', b'Quit'), ()),
                ('Enter', b'Enter your OpenRouter API key (ESC to cancel):', (), (b'required',)),
                ('TEXT:' + FAKE_KEY, stars, (), (fake,)),
                ('Enter', b'Threads are saved conversations.', (b'OK', b"Don't show again"), (stars,)),
                ('Enter', b'LIST F2 new', (b'Sessions',), (b'Threads are saved',)),
                # Relaunch with the stored key: vendor and key steps are skipped.
                ('F10', b'Threads are saved conversations.', (), (b'Welcome', b'Choose an LLM vendor')),
                ('Down', b'Threads are saved conversations.', (), ()),
                ('Enter', b'LIST F2 new', (b'Sessions',), (b'Threads are saved',)),
                # Relaunch after "Don't show again": straight to the session list.
                ('F10', b'LIST F2 new', (b'Sessions',), (b'Threads are saved', b'Welcome')),
            ]
        elif args.negative:
            steps = [
                (None, b'LIST F2 new', (b'Sessions',), ()),
                ('F2', b'LIST created Session 1', (b'Session 1 [ready]',), ()),
                ('F3', b'SESSION Session 1 ready', (b'USER_SENTINEL',), ()),
                ('C-d', b'SESSION Session 1 running', (b'USER_SENTINEL',), ()),
                ('F6', b'```sh', (b'USER_SENTINEL', b'echo hello'), ()),
                ('F12', b'SESSION Session 1 completed', (b'USER_SENTINEL', b'echo hello'), ()),
            ]
        elif args.markdown:
            steps = [
                (None, b'LIST F2 new', (b'Sessions',), ()),
                ('F2', b'LIST created Session 1', (b'Session 1 [ready]',), ()),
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
                (None, b'LIST F2 new', (b'Sessions',), ()),
                ('F2', b'LIST created Session 1', (b'Session 1 [ready]',), ()),
                ('F3', b'SESSION Session 1 ready VIEW bottom', (), ()),
                ('F5', b'SESSION Session 1 running VIEW bottom', (b'Prompt Session 1',), ()),
                ('F6', b'SESSION Session 1 completed VIEW bottom', (b'History line 39',), ()),
                ('F7', b'SESSION Session 1 completed VIEW away', (b'History line 14',), ()),
                ('F4', b'LIST F2 new', (b'Session 1 [completed]',), ()),
                ('F3', b'SESSION Session 1 completed VIEW away', (b'History line 14',), ()),
                ('F11', b'SESSION Session 1 running VIEW away', (b'History line 14',), ()),
                ('F6', b'SESSION Session 1 completed VIEW away', (b'History line 14',), ()),
                ('F8', b'SESSION Session 1 completed VIEW bottom', (b'History line 39',), ()),
                ('F11', b'SESSION Session 1 running VIEW bottom', (b'Viewport update',), ()),
                ('F6', b'SESSION Session 1 completed VIEW bottom', (b'History line 39',), ()),
                ('F11', b'SESSION Session 1 running VIEW bottom', (b'Viewport update',), ()),
            ]
        elif args.sessions:
            steps = [
                (None, b'LIST F2 new', (b'Sessions',), ()),
                ('F2', b'LIST created Session 1', (b'Session 1 [ready]',), (b'[completed]',)),
                ('F2', b'LIST created Session 2', (b'Session 1 [ready]', b'Session 2 [ready]'), (b'[completed]',)),
                ('F7', b'> Session 1 [ready]', (), ()),
                ('F3', b'SESSION Session 1 ready', (b'Prompt Session 1',), (b'Session 2 answer',)),
                ('End', b'SESSION Session 1 ready', (b'Prompt Session 1',), ()),
                ('Enter', b'SESSION Session 1 ready', (b'Prompt Session 1',), ()),
                ('TEXT:draft-line-2', b'SESSION Session 1 ready', (b'draft-line-2',), ()),
                ('Escape', b'Focus: transcript', (), ()),
                ('F4', b'LIST F2 new', (b'Session 1 [ready]', b'Session 2 [ready]'), ()),
                ('F3', b'SESSION Session 1 ready', (b'draft-line-2',), ()),
                ('TEXT:focus-probe', b'SESSION Session 1 ready', (), (b'focus-probe',)),
                ('BTab', b'Focus: composer', (), ()),
                ('TEXT:cursor-restored', b'Focus: composer', (b'draft-line-2cursor-restored',), ()),
                ('F5', b'SESSION Session 1 running', (b'Prompt Session 1', b'draft-line-2cursor-restored'), (b'Session 2 answer',)),
                ('TEXT:busy-note', b'SESSION Session 1 running', (b'busy-note',), ()),
                ('F5', b'Busy: draft preserved', (b'busy-note',), ()),
                ('F4', b'LIST F2 new', (b'Session 1 [running]', b'Session 2 [ready]'), ()),
                ('F8', b'> Session 2 [ready]', (), ()),
                ('F3', b'SESSION Session 2 ready', (b'Prompt Session 2',), (b'Prompt Session 1',)),
                ('F4', b'LIST F2 new', (b'Session 1 [running]',), ()),
                ('F7', b'> Session 1 [running]', (), ()),
                ('F3', b'SESSION Session 1 running', (b'busy-note',), (b'Session 2 answer',)),
                ('F6', b'SESSION Session 1 completed', (b'Session 1 answer',), (b'Session 2 answer',)),
                ('F4', b'LIST F2 new', (b'Session 1 [completed]', b'Session 2 [ready]'), ()),
                ('F8', b'> Session 2 [ready]', (), ()),
                ('F11', b'> Session 2 [paused, 1 waiting]', (), (b'Session 1 answer',)),
                ('F3', b'SESSION Session 2 running', (b'Prompt Session 2',), (b'Session 1 answer',)),
                ('F6', b'SESSION Session 2 completed', (b'Session 2 answer',), (b'Session 1 answer',)),
                ('F9', b'SESSION Session 2 failed', (b'Trigger fake failure',), (b'Session 1 answer',)),
                ('F4', b'LIST F2 new', (b'Session 1 [completed]', b'Session 2 [failed]'), ()),
                ('F7', b'> Session 1 [completed]', (), ()),
                ('F3', b'SESSION Session 1 completed', (b'Session 1 answer',), (b'Session 2 answer',)),
            ]
        else:
            steps = [
                (None, b'Replay ready:', (b' Run the fake tool\n', b' and return its result.\n'), ()),
                ('F5', b'Completed.', (b' Thinking:\n', b' Tool result [smoke-call]:\n',
                                       b' fake tool observation\n', b' Assistant:\n', b' Fake run completed.\n'), ()),
            ]
        current = 1
        for step, (key, marker, required, absent) in enumerate(steps):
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
            state = wait_state(sock, launch_dump(current), marker)
            for expected in required:
                if expected not in state[0]:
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
            for step, keys in ((6, ('i', 'ESC')), (7, ('ESC',))):
                cells = navigation_cells((result / f'step{step}.ansi').read_bytes().splitlines()[24])
                text = ''.join(c for c, _, _ in cells)
                for key in keys:
                    base = text.find('FocusInput:i') if key == 'i' else text.rfind('ESC')
                    pos = base + len('FocusInput:') if key == 'i' and base >= 0 else base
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
            if not ('Focus: transcript' in history[18] and 'FocusInput:i Back:ESC' in history[24] and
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
                    '${file:~/openrouter-apikey.txt}' not in settings or 'openrouter.ai/api/v1' not in settings):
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
                         ('help', 9, '144951.240', range(20, 34), ())]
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
        tmux(sock, 'send-keys', '-t', 'probe', 'F10')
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
