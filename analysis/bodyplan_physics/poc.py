"""Reproduce the conservation, adversarial and common-garden assays."""
import time

import numpy as np

from ecology import run
from physics import FOUNDER, HI, LO, REF, allocate, express, medium, oral_rate

EVALUATION = (3109, 3251, 3461, 3691, 3821, 3989)


def capabilities(rows, f, grams, band):
    p = express(rows,grams=grams,f=f)
    return np.column_stack((oral_rate(p,110,1.), oral_rate(p,38,1.)*(p['height']>=float(np.float32(band))),
                            p['land'],p['swim']))


def adversary(grams, band):
    # Exact meadow optimum at m=8, x=2, forage resistance 110, fibre=mouth=1.
    m = grams*.001
    x = np.cbrt(m)
    q = (1-110/(1000*x))/(1/(72*x*x)+1/(72*m))
    grazer = FOUNDER.copy()
    grazer[1], grazer[4] = 0,1
    grazer_f = np.array([0,0,q/(72*m),0,1-q/(72*m),0])
    rng = np.random.default_rng(1701)
    targets = np.array([q, .3858*q, 4, 3])
    # Hand-built long-neck/long-leg search seed for high-band feasibility.
    tall = LO.copy()
    tall[1:5] = .8,.1,.3,1
    tall[7:10] = 1.2,.10,1
    elites = None
    for _ in range(12):
        n = 2400
        genes = rng.random((n,len(LO)))
        f = rng.dirichlet([1,.45,1,.4,1,.4],n)
        if elites is not None:
            parent = rng.integers(len(elites),size=n//2)
            genes[:n//2] = np.clip(elites[parent]+rng.normal(0,.08,(n//2,len(LO))),0,1)
            tissue = np.maximum(0,elite_f[parent]+rng.normal(0,.04,(n//2,6)))
            f[:n//2] = tissue/np.maximum(tissue.sum(1,keepdims=True),1e-10)
        rows = LO+genes*(HI-LO)
        rows[:,0] = np.rint(rows[:,0])
        rows[:,9::5] = np.rint(rows[:,9::5])
        rows = np.vstack((rows,grazer,HI,tall))
        f = np.vstack((f,grazer_f,REF,REF))
        # Retain nondominated contenders for the four endpoints and max-min.
        if elites is not None:
            rows=np.vstack((rows,elite_rows))
            f=np.vstack((f,elite_f))
        f = allocate(f)
        score = capabilities(rows,f,grams,band)
        metrics = np.column_stack((score, (score/targets).min(1)))
        order = np.argsort(metrics,axis=0)[-20:].ravel()
        elite_rows,elite_f = rows[order],f[order]
        elites = (elite_rows-LO)/(HI-LO)
    best = np.argmax(metrics,axis=0)
    # Every positive graze/swim pair obeys this dual relaxation. Drop
    # nonnegative tissue and use the wet drag floor and eta <= 1.
    def necessary(t):
        v = targets[3]*t
        u = targets[2]*t
        work = (.018*x*x*u*u*(u+.25) + .30*x*x*v*v*(v+.25))/1.1
        work = max(work,.30*x*x*v*v*(v+.25),.018*x*x*u*u*(u+.25))
        return 110/(1000*x) + t*q*(1/(72*x*x)+1/(72*m)) + work/(36*m)
    lo,hi=0.,1.
    for _ in range(50):
        mid=(lo+hi)/2
        if necessary(mid)>1:
            hi=mid
        else:
            lo=mid
    print('witnesses at',grams,'g, fruit at',band,'m (g/s,g/s,m/s,m/s)')
    for name,i in zip(('meadow','canopy','pursuit','aquatic','max-min'),best):
        print(name,score[i].round(4), 'f=',f[i].round(3),'plan=',rows[i,:5].round(3))
    for i in (best[1],best[-1]):
        print('replay active segments',rows[i,5:].reshape(8,5)[:int(rows[i,0])].tolist(),
              'globals',rows[i,:5].tolist(),'tissues',f[i].tolist())
    assert np.isclose(score[best[0],0],q) and metrics[best[-1],-1]<=hi
    print('max-min achieved / continuous dual upper',metrics[best[-1],-1],hi,
          'all-max at reference tissues',capabilities(HI[None,:],REF,grams,band)[0])


def motion_assay():
    # Scalar 60 Hz work reconciliation, with zero charge and coasting tails.
    rng = np.random.default_rng(1701)
    for grams in (1,64000):
        for plan in (LO,HI,FOUNDER):
            for f in (*np.eye(6),REF):
                p={k:v[0] for k,v in express(plan[None,:],grams,f,brood=grams//4).items()}
                assert np.isclose(p['volume'],p['mass']/1000) and p['inertia']>0
                assert all(np.isfinite(list(p.values())))
                mass,I,a=p['mass'],p['inertia'],p['arm']
                vx,vy,omega = 0.,0.,0.
                charge = start = 10_000_000
                heat = kinetic = 0
                for tick in range(180):
                    D,F,P,Y,Y1=medium(p, (0,p['hip']*.5,p['hip']+p['width'])[tick//60], np.hypot(vx,vy))
                    fx,fy,t=rng.uniform(-1,1,3)*[F,F,F*a]
                    norm=np.hypot(fx,fy)+abs(t)/a
                    lin=(max(0,fx*vx+fy*vy)+max(0,t*omega)+.25*norm)/60
                    quad=((fx*fx+fy*fy)/mass+t*t/I)/7200
                    avail=charge if tick<120 else 0
                    budget=min(P/60,avail*.25e-6)
                    scale=min(1,F/norm) if norm else 0
                    if scale*(lin+quad*scale)>budget:
                        scale=2*budget/(lin+np.sqrt(lin*lin+4*quad*budget)) if budget else 0
                    vx+=fx*scale/(60*mass)
                    vy+=fy*scale/(60*mass)
                    omega+=t*scale/(60*I)
                    damp=1+D*np.hypot(vx,vy)/(60*mass)
                    vx/=damp
                    vy/=damp
                    omega/=1+(Y*abs(omega)+Y1)/(60*I)
                    after=int(.5e6*(mass*(vx*vx+vy*vy)+I*omega*omega)+.5)
                    debit=min(avail,int(np.ceil(4e6*scale*(lin+quad*scale))))
                    emitted=debit+kinetic-after
                    assert emitted>=0
                    heat+=emitted
                    charge-=debit
                    kinetic=after
                    assert charge+heat+kinetic==start


def outcome(traces,pedigree):
    if len(traces)!=2 or not pedigree:
        return False,False, np.full(4,np.nan)
    # Late-census directional effects; NaNs fail an unavailable comparison.
    effects=np.array([[t[1,0]-t[3,0],t[3,4]-t[1,4],t[2,3]-t[1,3],t[0,5]-t[1,5]]
                      for t in traces]).min(0)
    pair=bool(np.all(effects[:2]>[.10,.40]) and pedigree[0]>.5)
    four=bool(pair and effects[2]>.30 and effects[3]>25)
    return pair,four,effects


if __name__ == '__main__':
    start=time.perf_counter()
    # Constructive boundary attacks, independent of search success.
    probe = np.broadcast_to(FOUNDER,(3,len(LO))).copy()
    probe[1,9::5] = 0
    probe[2,3] = 0
    attack = express(probe)
    assert attack['defense'][1] > attack['defense'][0] > attack['defense'][2] == 65
    assert attack['land'][1] < .61 < attack['land'][0]
    for grams in (1,8000,64000):
        rng = np.random.default_rng(1701)
        candidates = rng.uniform(LO,HI,(2000,len(LO)))
        candidates[:,0] = np.rint(candidates[:,0])
        candidates[:,9::5] = np.rint(candidates[:,9::5])
        assert np.all(express(candidates,grams)['height'] <= 5.70652*np.cbrt(grams/1e6))
    motion_assay()
    adversary(8000,.55)
    adversary(64000,1.2)
    for seed in (1701,*EVALUATION):
        for mode in ('coupled','baseline','blind','flat'):
            traces,pedigree,digest,n=run(seed,mode)
            pair,four,effects=outcome(traces,pedigree)
            other=run(seed,mode,workers=4)
            assert digest==other[2]
            print(seed,mode,'local pair/four',int(pair),int(four),'min contrasts',effects.round(3),
                  'height r',np.round(pedigree,2),'last N',n,'digest',digest[:12])
    for seed in EVALUATION:
        counts=[]
        for mode in ('coupled','baseline','blind','flat'):
            t,r,h,n=run(seed,mode,engine_cost=True)
            assert run(seed,mode,4,engine_cost=True)[2]==h
            counts.append(outcome(t,r)[:2])
        print('production-cost sensitivity',seed, np.asarray(counts,dtype=int).tolist())
    print('residuals g/uJ/CNWE = 0/0/0,0,0,0; seconds',round(time.perf_counter()-start,3))
