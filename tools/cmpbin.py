"""Summarise byte-level differences between two files (or ranges)."""
import sys
a=open(sys.argv[1],'rb').read(); b=open(sys.argv[2],'rb').read()
print('sizes',len(a),len(b),'identical' if a==b else '')
if a==b: sys.exit()
n=min(len(a),len(b)); runs=[];i=0
while i<n:
    if a[i]!=b[i]:
        j=i
        while j<n and a[j]!=b[j]: j+=1
        runs.append((i,j)); i=j
    else: i+=1
print('first diff at 0x%x, %d differing runs, %d bytes differ'%(runs[0][0],len(runs),sum(j-i for i,j in runs)) if runs else 'common prefix identical')
for i,j in runs[:12]: print('  0x%06x..0x%06x'%(i,j))
