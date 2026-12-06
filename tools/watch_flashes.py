# Counts speedometer flashes in a PS2X_WATCH_LOG: presents whose red mean rises by 60+ over the present before the
# rise (and by 40 more than blue does) to 235 or more and 60 above blue (the red end of the bar over the whole
# rectangle; a white flash of the scene behind the dial is not counted), and is back
# within 5 presents. Usage: tools/watch_flashes.py <watch.log> (rectangle 0.9726,0.729,0.9798,0.771 at 21:9, HUD scale 100).
import sys
v=[]
for l in open(sys.argv[1]):
    r=l.split()
    if len(r)>=6: v.append((int(r[0]),int(r[1]),int(r[2]),float(r[3]),float(r[4]),float(r[5])))
out=[];i=1
while i<len(v)-6:
    b=v[i-1]; dr=v[i][3]-b[3]; db=v[i][5]-b[5]
    if dr>=60 and dr-db>=40 and v[i][3]>=235 and v[i][3]-v[i][5]>=60:
        for k in range(1,6):
            if abs(v[i+k][3]-b[3])<25:
                out.append((v[i][0],v[i][1],k)); i+=k; break
    i+=1
secs=(v[-1][1]-v[0][1])
print('presents',len(v),'fields',secs,'flashes',len(out))
print(' '.join('%d@%d(%d)'%(o[0],o[1],o[2]) for o in out))
