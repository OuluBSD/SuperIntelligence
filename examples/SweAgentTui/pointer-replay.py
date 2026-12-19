#!/usr/bin/env python3
"""Deterministic xterm/tmux real-pointer drag, using a task-owned Xvfb :107."""
import os, subprocess, sys, tempfile, time
from pathlib import Path
binary = Path(sys.argv[1]).resolve(strict=True)
root = Path(tempfile.mkdtemp(prefix='sweagent-pointer-'))
display = ':107'
sockpath = Path('/tmp/.X11-unix/X107')
if sockpath.exists() or Path('/tmp/.X107-lock').exists():
    raise SystemExit('display :107 socket or lock already exists; refusing to alter it')
env = dict(os.environ, DISPLAY=display)
server = subprocess.Popen(['Xvfb', display, '-screen', '0', '1200x900x24', '-nolisten', 'tcp'], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

def call(*a): return subprocess.check_output(a, env=env, stderr=subprocess.PIPE)
def tm(sock, *a): return call('tmux', '-L', sock, *a)
def stable(sock, dump, marker):
    deadline=time.monotonic()+15; previous=None; count=0
    while time.monotonic()<deadline:
        screen=tm(sock,'capture-pane','-pt','probe'); ansi=tm(sock,'capture-pane','-pet','probe')
        try: attrs=(dump/(binary.name+'_latest.attrs')).read_bytes(); text=(dump/(binary.name+'_latest.txt')).read_bytes()
        except FileNotFoundError: time.sleep(.1); continue
        state=(screen,ansi,text,attrs)
        if marker in screen and marker in text and state==previous:
            count+=1
            if count>=3: return state
        else: count=0
        previous=state; time.sleep(.1)
    raise RuntimeError(f'timeout {marker!r}; screen={screen!r}; root={root}')

def save(out, tag, data):
    for suffix, content in zip(('txt','ansi','dump.txt','attrs'),data): (out/f'{tag}.{suffix}').write_bytes(content)

def wait_event(path, token):
    deadline=time.monotonic()+5
    while time.monotonic()<deadline:
        if path.exists() and token in path.read_text().splitlines(): return
        time.sleep(.02)
    raise RuntimeError(f'mouse event {token!r} absent; observed={path.read_text() if path.exists() else "<none>"}; root={root}')

try:
    deadline=time.monotonic()+5
    while not sockpath.exists() and server.poll() is None and time.monotonic()<deadline: time.sleep(.05)
    lockpath = Path('/tmp/.X107-lock')
    if not sockpath.exists() or server.poll() is not None:
        if server.poll() is None: server.terminate()
        _, error = server.communicate(timeout=5)
        raise RuntimeError('Xvfb :107 failed: '+error.decode(errors='replace'))
    if not lockpath.exists() or lockpath.read_text().strip() != str(server.pid):
        raise RuntimeError('display :107 ownership could not be verified; refusing to attach')
    for run in (1,2):
        out=root/f'replay-{run}'; out.mkdir()
        work=root/f'work-{run}'; dump=work/'dump'; home=work/'home'; dump.mkdir(parents=True); home.mkdir()
        sock=f'sweagent-pointer-{os.getpid()}-{run}'; xterm=None
        try:
            tm(sock,'new-session','-d','-s','probe','-x','80','-y','25',
               f'env TERM=xterm-256color UPP_TUI_STRICT_FONTS=0 HOME={home} SWEAGENT_POINTER_LOG={work / "pointer.log"} UPP_TUI_DUMP_INTERVAL=50 UPP_TUI_DUMP_DIR={dump} {binary} --viewport-replay')
            tm(sock,'set-option','-g','status','off'); tm(sock,'set-option','-g','mouse','on'); tm(sock,'set-option','-g','window-size','manual')
            title=f'sweagent-pointer-{os.getpid()}-{run}'
            xterm=subprocess.Popen(['xterm','-title',title,'-geometry','80x25+20+20','-fn','9x15','-e','tmux','-L',sock,'attach','-t','probe'],env=env,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            deadline=time.monotonic()+10; wid=None
            while time.monotonic()<deadline:
                try: wid=call('xdotool','search','--name','^'+title+'$').splitlines()[0].decode(); break
                except (subprocess.CalledProcessError,IndexError): time.sleep(.05)
            if not wid: raise RuntimeError('xterm window did not appear')
            stable(sock,dump,b'LIST F2 new')
            for key,marker in [('F2',b'LIST created Session 1'),('F3',b'SESSION Session 1 ready VIEW bottom'),('F5',b'SESSION Session 1 running VIEW bottom'),('F6',b'SESSION Session 1 completed VIEW bottom')]:
                tm(sock,'send-keys','-t','probe',key); stable(sock,dump,marker)
            for width,height in [(80,25),(40,15)]:
                tm(sock,'resize-window','-t','probe','-x',str(width),'-y',str(height))
                tm(sock,'send-keys','-t','probe','F8')
                before=stable(sock,dump,b'What can I help with?')
                rows=before[0].decode().splitlines(); thumb=next(y for y,line in enumerate(rows) if len(line)>=width and line[width-1]=='█')
                save(out,f'{width}x{height}-before',before)
                x=2+(width-1)*9+4; start=2+thumb*15+7; target=2+2*15+7
                (work/'pointer.log').write_text('')
                call('xdotool','windowfocus','--sync',wid); call('xdotool','mousemove','--sync','--window',wid,str(x),str(start)); call('xdotool','mousedown','1')
                wait_event(work/'pointer.log', f'down {width-1},{thumb}')
                call('xdotool','mousemove','--sync','--window',wid,str(x),str(target))
                wait_event(work/'pointer.log', f'motion {width-1},2')
                call('xdotool','mouseup','1')
                wait_event(work/'pointer.log', f'up {width-1},2')
                deadline=time.monotonic()+5; after=None
                while time.monotonic()<deadline:
                    after=stable(sock,dump,b'What can I help with?')
                    if after[0] != before[0]: break
                save(out,f'{width}x{height}-after',after)
                arows=after[0].decode().splitlines(); positions=[y for y,line in enumerate(arows) if len(line)>=width and line[width-1]=='█']
                (out/f'{width}x{height}-drag.txt').write_text(f'down_cell={width-1},{thumb}\nmotion_cell={width-1},2\nup_cell={width-1},2\nafter_thumb={positions}\n')
                if not positions or positions[0] >= thumb: raise RuntimeError(f'drag failed size={width}x{height}, start={thumb}, after={positions}, root={root}')
            tm(sock,'send-keys','-t','probe','F10')
        finally:
            subprocess.run(['tmux','-L',sock,'kill-server'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            if xterm and xterm.poll() is None: xterm.terminate(); xterm.wait(timeout=5)
    left,right=root/'replay-1',root/'replay-2'
    a=sorted(p.name for p in left.iterdir()); b=sorted(p.name for p in right.iterdir())
    if a!=b or any((left/n).read_bytes()!=(right/n).read_bytes() for n in a): raise RuntimeError(f'replay artifacts differ: {root}')
    print(f'PASS: 80x25 and 40x15 pointer drags, {len(a)} files per replay byte-identical; {root}')
finally:
    if server.poll() is None: server.terminate(); server.wait(timeout=5)
