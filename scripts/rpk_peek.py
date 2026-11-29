"""Print the readable strings at the start of a file of the game archive.
   python rpk_peek.py <ms3.psarc> <name in archive> [bytes=600000] [count=80]"""
import re, subprocess, sys
psarc = sys.argv[1]; name = sys.argv[2]
n = int(sys.argv[3]) if len(sys.argv) > 3 else 600000
cnt = int(sys.argv[4]) if len(sys.argv) > 4 else 80
p = subprocess.Popen([sys.executable, r'I:\Projets\Recomp\MotorStorm\scripts\psarc.py', psarc, 'cat', name], stdout=subprocess.PIPE)
d = p.stdout.read(n)
p.kill()
print(len(d), 'bytes read; first 16:', d[:16].hex())
ss = re.findall(rb'[ -~]{6,}', d)
print(len(ss), 'strings')
for s in ss[:cnt]:
    print('  ', s.decode('latin-1')[:150])
