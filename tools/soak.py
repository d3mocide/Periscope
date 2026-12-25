#!/usr/bin/env python3
"""soak.py <port> <name> <hours> <outdir> [c5]
Soak test: drives one board through random mode changes (Live, Panorama with
drags, Find, Signals, Home) for hours over its console, asking `heap` every
15 s and `tasks` every 10 steps. Writes <outdir>/<name>.csv (heap and rate
samples), <name>.events (faults, resets) and <name>.log (raw console).
Use an outdir under captures/ (git-ignored): bench logs stay out of git.
Only receive-side console commands are sent. Opening a CH340 port resets
the board; that first reset is not counted. Summarise with soaksum.py.
Example, all three boards at once:
  for b in "ttyUSB1 cyd28" "ttyUSB0 cyd35" "ttyACM0 c5 c5"; do set -- $b
    tools/soak.py /dev/$1 $2 2 captures/soak $3 & done; wait
  tools/soaksum.py captures/soak"""
import serial, sys, time, random, re, os
port, name, hours, out = sys.argv[1], sys.argv[2], float(sys.argv[3]), sys.argv[4]
os.makedirs(out, exist_ok=True)
c5 = len(sys.argv) > 5 and sys.argv[5] == 'c5'
random.seed(name)
s = serial.Serial(); s.port = port; s.baudrate = 115200; s.timeout = 0.05; s.dtr = False; s.rts = False; s.open()
raw = open(f'{out}/{name}.log', 'a', buffering=1)
csv = open(f'{out}/{name}.csv', 'a', buffering=1)
ev = open(f'{out}/{name}.events', 'a', buffering=1)
if csv.tell() == 0: csv.write('t,mode,up,free,runmin,largest,rate\n')
t0 = time.time(); buf = ''; last_up = -1; mode = 'boot'; rate = ''
FAULT = re.compile(r'Guru|abort\(\)|assert|Backtrace|task_wdt|stack overflow|rst:0x|LoadStore|panic|E \(\d+\)')
def event(msg):
    ev.write(f'{time.time()-t0:9.1f} {mode:8s} {msg}\n')
def pump(secs):
    global buf, last_up, rate
    end = time.time() + secs
    while time.time() < end:
        d = s.read(4096)
        if not d: continue
        txt = d.decode('utf-8', 'replace'); raw.write(txt); buf += txt
        while '\n' in buf:
            line, buf = buf.split('\n', 1)
            if FAULT.search(line) and not (time.time() - t0 < 15 and 'rst:' in line): event('FAULT ' + line.strip()[:200])
            m = re.search(r'scan: (?:pan \S+: )?([\d.]+) (fps|sweeps/s)', line)
            if m: rate = m.group(1) + ('f' if m.group(2) == 'fps' else 's')
            m = re.search(r'@OK heap internal free=(\d+) runmin=(\d+) largest=(\d+).*up=(\d+)s', line)
            if m:
                fr, rm, lg, up = map(int, m.groups())
                if last_up >= 0 and up < last_up: event(f'RESET uptime {last_up} -> {up}')
                last_up = up
                csv.write(f'{time.time()-t0:.0f},{mode},{up},{fr},{rm},{lg},{rate}\n')
def send(c):
    s.write((c + '\n').encode()); pump(0.6)
bands = [0, 1, 2] if c5 else [0, 1]
pump(10)
end = t0 + hours * 3600; n = 0
while time.time() < end:
    r = random.random()
    if r < 0.2:
        mode = 'live'; rate = ''; send(f'scan {random.randint(0, 3)} {random.randint(0, 3)}')
    elif r < 0.45:
        mode = 'pan'; rate = ''; send(f'pan {random.choice(bands)} {random.randint(0, 3)}')
        for _ in range(random.randint(0, 3)):
            pump(random.uniform(2, 6)); send(f'drag {random.choice([-1, 1]) * random.randint(20, 200)}')
    elif r < 0.6:
        mode = 'find'; rate = ''
        khz = random.choice([random.randint(2402000, 2480000)] + ([random.randint(5180000, 5825000)] if c5 else []))
        send(f'find {khz}')
    elif r < 0.85:
        mode = 'signals'; rate = ''; send('go signals')
        if random.random() < 0.3: pump(5); send('sigs')
    else:
        mode = 'home'; rate = ''; send('go home')
    dwell = random.uniform(15, 60)
    tq = time.time() + dwell
    while time.time() < tq:
        pump(min(15, tq - time.time())); send('heap')
    n += 1
    if n % 10 == 0: send('tasks')
event(f'END after {n} steps')
