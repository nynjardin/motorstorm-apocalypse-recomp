"""Cut a PS3_FTRACE text trace to a window of game time: python ft_cut.py <in> <out> <from s> <to s>"""
import sys

src, dst, t0, t1 = sys.argv[1], sys.argv[2], float(sys.argv[3]) * 1e6, float(sys.argv[4]) * 1e6
n = 0
with open(src) as f, open(dst, 'w') as o:
    for line in f:
        if line[0] in '#T':
            o.write(line)
            continue
        p = line.split()
        if t0 <= float(p[4]) < t1:
            o.write(line)
            n += 1
print('%d spans kept' % n)
