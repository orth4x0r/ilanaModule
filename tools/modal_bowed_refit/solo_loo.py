"""Overfitting check for the pizzicato tables (2026-12-07, round 19): each note played with its neighbours'
rows (MIDI -1 and +1) instead of its own, in dB from Spitfire (tools/db_error.py).
  python3 solo_loo.py TABLE_DIR TAG     (TABLE_DIR holds pizz_<inst>.json; the repo's are put back after)
"""
import fcntl, json, os, shutil, subprocess, sys
import numpy as np
import solo
import solo_fit as F
import db_error as D
H = os.path.dirname(os.path.abspath(__file__)) + "/"
src, tag = sys.argv[1], sys.argv[2]
insts=['violin','viola','cello','bass']
def build(shift,out):
    with open('/tmp/modal_bowed_rebuild.lock','w') as lk:
        fcntl.flock(lk,fcntl.LOCK_EX)
        for i in insts: shutil.copy(H+'pizz_%s.json'%i,'/tmp/keep_%s.json'%i)
        try:
            for i in insts:
                t=json.load(open(src+'/pizz_%s.json'%i)); n=t['notes']
                t['notes']={k:(n[str(int(k)+shift)] if str(int(k)+shift) in n else n[k]) for k in n}
                json.dump(t,open(H+'pizz_%s.json'%i,'w'))
            subprocess.run([sys.executable,H+'write_engine.py','--notes'],check=True,stdout=subprocess.DEVNULL)
            subprocess.run([F.BUILD,out],check=True)
        finally:
            for i in insts: shutil.copy('/tmp/keep_%s.json'%i,H+'pizz_%s.json'%i)
            subprocess.run([sys.executable,H+'write_engine.py','--notes'],check=True,stdout=subprocess.DEVNULL)
for s in (0,-1,1): build(s,os.path.join(os.environ.get('WORK', '/tmp'), 'solo_render_loo%d')%s)
for i in insts:
    ms=solo.notes(i,'pizz'); r={}
    for s in (0,-1,1):
        T=solo.render(i,ms,(0.5,),art='pizz',binary=os.path.join(os.environ.get('WORK', '/tmp'), 'solo_render_loo%d')%s)
        r[s]=np.mean([D.error(solo.ref_stereo(i,m,'pizz'),T[m][0])['mean'] for m in ms])
    print(tag,i,'own %.2f  neighbour rows %.2f'%(r[0],(r[-1]+r[1])/2),flush=True)
