# How much of a recording is the 440 Hz test tone, second by second
import subprocess, sys, struct, math
p = subprocess.run(['ffmpeg','-v','error','-i',sys.argv[1],'-ac','1','-ar','8000','-f','s16le','-'],capture_output=True).stdout
x = struct.unpack('<%dh' % (len(p)//2), p)
for s in range(len(x)//8000):
    b = x[s*8000:(s+1)*8000]; e = sum(v*v for v in b)/8000 or 1e-9
    c = sum(v*math.cos(2*math.pi*440*i/8000) for i,v in enumerate(b)); q = sum(v*math.sin(2*math.pi*440*i/8000) for i,v in enumerate(b))
    print(s, '%.1f dBFS, 440 Hz share %.0f%%' % (10*math.log10(e/32768**2), 100*2*(c*c+q*q)/8000**2/e))
