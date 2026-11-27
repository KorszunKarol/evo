"""Rebuild and run the standalone BiomechanicsV2 experiments with python3 -B."""
import gzip
import hashlib
import itertools
import json
import os
from pathlib import Path
import subprocess
import time

started = time.perf_counter()
HERE = Path(__file__).resolve().parent
os.environ["TMPDIR"] = str(HERE)
os.environ["OPENBLAS_NUM_THREADS"] = "1"
os.environ["MPLCONFIGDIR"] = str(HERE / ".mpl")
import numpy as np
from scipy.integrate import solve_ivp
from certificate import attack, certificates, literal

EXE = HERE / ".arena"
SEEDS = range(101, 107)
ARMS = {"baseline":720, "instant":720, "common_motor":720, "demand_fed":240}
COLUMNS = ["N","plant_dominant","mixed","animal_dominant","unfed","living_killers",
           "founders","max_generation","plant_g","carcass_g"]


def run(*args):
    raw = subprocess.check_output([EXE, *map(str,args)])
    return json.loads(raw)


def save_gzip(name, value):
    data=json.dumps(value, separators=(",",":"), allow_nan=False).encode()
    (HERE/name).write_bytes(gzip.compress(data,compresslevel=2,mtime=0))
    return hashlib.sha256(data).hexdigest()


def morphology(records, scales, rng, trials=499):
    rows=np.asarray(records)
    rows=rows[rows[:,4]>=0]
    traits=rows[:,:3].copy()
    traits[:,0]=np.log(traits[:,0])
    z=(traits-traits.mean(axis=0))/scales
    lab=rows[:,4].astype(int)
    sizes=np.bincount(lab,minlength=3)
    if min(sizes)==0:
        return dict(count=sizes.tolist(),between=None,p=None,means=[])
    def between(labels):
        group_sum=np.stack([np.bincount(labels,weights=col,minlength=3) for col in z.T])
        return float(np.sum(group_sum**2/sizes)/len(lab))
    actual=between(lab)
    exceed=sum(between(rng.permutation(lab))>=actual for _ in range(trials))
    means=[np.mean(rows[lab==k],axis=0)[[0,1,2,3,6]].tolist() for k in range(3)]
    return dict(count=sizes.tolist(),between=actual,p=(1+exceed)/(trials+1),means=means)


def summarize(row, scales):
    tr=np.array(row["trace"])
    last=tr[361:] if len(tr)>361 else tr[1:]
    rng=np.random.default_rng(31415+row["seed"])
    return dict(seed=row["seed"],mean=float(last[:,0].mean()),lo=int(last[:,0].min()),
                hi=int(last[:,0].max()),full_range=[int(tr[:,0].min()),int(tr[:,0].max())],
                end=tr[-1].tolist(),n_at_120=int(tr[120,0]),troughs=last.min(axis=0).tolist(),
                peaks=last.max(axis=0).tolist(),mean_guilds=last[:,:5].mean(axis=0).tolist(),
                persistent=bool(np.all(last[:,1]>0) and np.all(last[:,3]>0)),
                morphology=morphology(row["adults"],scales,rng),
                founder_morphology=morphology(row["founder_sample"],scales,rng),
                **{k:v for k,v in row.items() if k not in {"arm","seed","trace","adults","founder_sample"}})


def renewal_balance(row):
    primary,plant,meat,plant_bound,meat_bound,dead_g,deaths,age=row["renewal"]
    beta_p=plant_bound/plant
    beta_c=meat_bound/meat
    recycled=meat/dead_g
    mass=dead_g/deaths
    lifetime=age/deaths
    n=lifetime*beta_p*(primary/360)/(mass*(1-beta_c*recycled))
    return dict(predicted_N=n,primary_g_round=primary/360,plant_bound=beta_p,meat_bound=beta_c,
                recycled=recycled,dead_g=mass,lifetime_rounds=lifetime)


def rm_window(pilot, plant_only):
    tr=np.asarray(pilot["trace"])[361:]
    n,plant,mixed,meat,unfed=tr[:,:5].mean(axis=0)
    H=plant+.5*(mixed+unfed)
    C=meat+.5*(mixed+unfed)
    K=float(np.asarray(plant_only["trace"])[361:,0].mean())
    kill=pilot["late_kills"]/len(tr)
    k=kill/C
    h=pilot["late_own_mouth_rounds"]/pilot["late_kills"]
    m=pilot["late_C_deaths"]/(len(tr)*C)
    a=k/(H*(1-h*k)); e=m/k
    r=kill/(H*(1-H/K))
    Hstar=m/(a*(e-m*h))
    Cstar=r*Hstar*(1-Hstar/K)/(a*Hstar/(1+a*h*Hstar))
    derivative=a/(1+a*h*Hstar)**2
    J=np.array([[r*(1-2*Hstar/K)-Cstar*derivative,-k],[e*Cstar*derivative,0]])
    eig=np.linalg.eigvals(J)
    def rhs(_,y):
        x,yc=y
        flux=a*x*yc/(1+a*h*x)
        return [r*x*(1-x/K)-flux,e*flux-m*yc]
    perturb=[]
    for x,y in ((.65,1.35),(1.35,.65)):
        sol=solve_ivp(rhs,(0,3600),[x*H,y*C],rtol=1e-10,atol=1e-10,dense_output=True)
        perturb.append([list(sol.sol(t)) for t in (0,360,720,3600)])
    return dict(H=Hstar,C=Cstar,N=Hstar+Cstar,K=K,Hopf=2*Hstar+1/(a*h),
                attack=a,handling=h,mortality=m,recruits=e,r=r,
                eigen=[[float(v.real),float(v.imag)] for v in eig],perturb=perturb,
                calibration_N=n)


def siphons():
    # Place order S soil, P leaves, A soma, B attached brood, C carcass.
    # The funded always-present basal mat is the catalyst in S -> P.
    reactions=[("S","P"),("P","S"),("PA","AS"),("PA","ABS"),("CA","AS"),("CA","ABS"),
               ("AB","A"),("A","C"),("AB","C"),("C","S")]
    candidates=[]
    for n in range(1,6):
        for combo in itertools.combinations("SPABC",n):
            q=set(combo)
            if all(not q.intersection(out) or q.intersection(inp) for inp,out in reactions):
                candidates.append(q)
    return dict(all=["".join(sorted(q)) for q in candidates],
                minimal=["".join(sorted(q)) for q in candidates if not any(p<q for p in candidates)])


def figure(runs, extended, defended):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    f,axes=plt.subplots(3,1,figsize=(8,7.5),constrained_layout=True)
    colors=plt.cm.viridis(np.linspace(.13,.87,6))
    for ax,rows,title in zip(axes[:2],[extended,defended],[
            "Finite light, serial carcasses · primary six seeds",
            "Abrasive browse at 2.57 W/m² · six fresh seeds"]):
        for color,row in zip(colors,rows):
            tr=np.array(row["trace"]); t=np.arange(len(tr))/120
            ax.plot(t,tr[:,0],color=color,lw=.85,label=str(row["seed"]))
        ax.axhspan(300,600,color="#6b95a5",alpha=.08)
        ax.set(xlabel="Game hours",ylabel="Living animals",title=title)
        ax.legend(ncol=6,fontsize=8,loc="lower right",frameon=False)
    palette={"baseline":"#176a87","instant":"#ba6d1e","common_motor":"#694b91","demand_fed":"#557c30"}
    labels={"baseline":"Funded mechanics","instant":"Instant kill transfer","common_motor":"Common motor","demand_fed":"Demand-fed supply"}
    for name,rows in runs.items():
        n=241
        values=np.array([[item[0] for item in v["trace"][:n]] for v in rows])
        t=np.arange(n)/120
        axes[2].plot(t,values.mean(axis=0),color=palette[name],label=labels[name],lw=1.8)
    axes[2].set(xlabel="Game hours",ylabel="Six-seed mean count",title="Matched first two hours")
    axes[2].legend(loc="upper left",fontsize=8,frameon=False)
    for ax in axes:
        ax.spines["top"].set_visible(False); ax.spines["right"].set_visible(False)
        ax.grid(axis="y",alpha=.16)
    f.savefig(HERE/"population.png",dpi=155)
    plt.close(f)


def main():
    subprocess.run(["c++","-std=c++20","-O3","-pipe","-fopenmp","-fno-fast-math","-ffp-contract=off",
                    "-Wall","-Wextra",str(HERE/"biomechanics_arena.cpp"),"-o",str(EXE)],check=True)
    cert=certificates()
    random_attack=attack(cert)
    fixtures=run("fixtures")
    pilot=run("baseline",71,720,380)
    diagnostic=run("plant_only",71,720,380)
    rm=rm_window(pilot,diagnostic)
    starts=[run("baseline",71,720,n) for n in (260,560)]
    runs={name:[run(name,seed,t,380) for seed in SEEDS] for name,t in ARMS.items()}
    if runs["baseline"][0]!=run("baseline",101,720,380):
        raise ValueError("ecology replay mismatch")
    # Longer follow-up is unconditional. Keep pairs of seeds and record every absorbing outcome.
    extended=[run("baseline",seed,2880,380) for seed in SEEDS]
    for nominal,longer in zip(runs["baseline"],extended):
        if nominal["trace"]!=longer["trace"][:721]:
            raise ValueError("prefix replay mismatch")
    clones={name:[run(name,seed,1440,380) for seed in SEEDS] for name in ("clone","clone_motor")}
    replication=[run("baseline",seed,720,380) for seed in range(211,217)]
    contact={name:[run(name,seed,1440,380) for seed in range(311,317)]
             for name in ("baseline","abrasive","abrasive_motor")}
    abrasive_pilot=run("abrasive",71,720,380)
    abrasive_plants=run("abrasive_plant_only",71,720,380)
    abrasive_long=[run("abrasive",seed,2880,380) for seed in range(311,317)]
    for short,long in zip(contact["abrasive"],abrasive_long):
        if short["trace"]!=long["trace"][:1441]:
            raise ValueError("abrasive prefix mismatch")
    light={name:[run(name,seed,2880,380,2.57) for seed in range(501,507)]
           for name in ("abrasive","abrasive_motor")}
    light_pilot=run("abrasive",71,720,380,2.57)
    light_plants=run("abrasive_plant_only",71,720,380,2.57)
    benches=[run("bench",n,1800) for n in (1,4,4,1,1,4)]
    if len({b["digest"] for b in benches})!=1:
        raise ValueError("worker-count digest mismatch")
    # The same within-seed founder variation standardizes every control.
    base_scales={}
    for row in runs["baseline"]:
        data=np.asarray(row["founder_sample"])[:,:3].copy()
        data[:,0]=np.log(data[:,0])
        base_scales[row["seed"]]=data.std(axis=0)
    summary={name:[summarize(row,base_scales[row["seed"]]) for row in rows] for name,rows in runs.items()}
    clone_summary={}
    for name,rows in clones.items():
        vals=[]
        for row in rows:
            s=base_scales[row["seed"]]
            tr=np.asarray(row["trace"])[721:]
            x=np.asarray(row["adults"])[:,:3]
            vals.append(dict(seed=row["seed"],habitat=morphology(row["adults"],s,np.random.default_rng(483+row["seed"])),
                             trait_sd=x.std(axis=0).tolist(),last6h_mean=float(tr[:,0].mean()),
                             guild_min=tr.min(axis=0)[:6].tolist(),gen=int(tr[-1,7])))
        clone_summary[name]=vals
    followup=[]
    for row in extended:
        tr=np.asarray(row["trace"])
        late=tr[-720:]
        followup.append(dict(seed=row["seed"],end=tr[-1].tolist(),last6h_mean=float(late[:,0].mean()),
                             last6h_range=[int(late[:,0].min()),int(late[:,0].max())],
                             full_range=[int(tr[:,0].min()),int(tr[:,0].max())],
                             guild_troughs=tr[361:,:6].min(axis=0).tolist(),
                             full_max_generation=int(tr[:,7].max()),
                             energy_error_uJ=row["energy_error_uJ"],matter_error_g=row["matter_error_g"]))
    raw_hash=save_gzip("observations.json.gz",dict(columns=COLUMNS,
              morph_columns=["target_kg","muscle","shell","actual_speed","dominant_patch","generation","jaw","fibre","gut","eye","reserve"],
              runs=runs,clones=clones,contact=contact,replication=replication,light=light,calibration=[pilot,diagnostic,*starts,abrasive_pilot,abrasive_plants,light_pilot,light_plants],extended=extended,abrasive_long=abrasive_long))
    rep=[]
    for row in replication:
        tr=np.asarray(row["trace"])[361:]
        rep.append(dict(seed=row["seed"],mean=float(tr[:,0].mean()),end=tr[-1].tolist(),
                        troughs=tr.min(axis=0).tolist(),peaks=tr.max(axis=0).tolist()))
    contact_summary={}
    for name,rows in contact.items():
        vals=[]
        for i,row in enumerate(rows):
            founders=np.asarray(contact["baseline"][i]["founder_sample"])[:,:3].copy()
            founders[:,0]=np.log(founders[:,0])
            last=np.asarray(row["trace"])[721:]
            vals.append(dict(seed=row["seed"],morph=morphology(row["adults"],founders.std(axis=0),
                             np.random.default_rng(247+row["seed"])),material_deaths=row["material_deaths"],
                             mean_N=float(last[:,0].mean()),trough=last.min(axis=0).tolist(),
                             ending=last[-1].tolist()))
        contact_summary[name]=vals
    optimum=np.array([w["lower"] for w in cert["specialists"].values()])
    field=[]
    for row in runs["baseline"]:
        a=np.asarray(row["adults"])
        score=literal(a[:,0],a[:,[1,2,8,9,6,10]],a[:,7])/optimum[:,None]
        field.append(dict(seed=row["seed"],upper_85_counts=(score>=.85).sum(axis=1).tolist(),
                          max_ratio=score.max(axis=1).tolist()))
    abrasive_validation=[]
    for row in abrasive_long:
        tr=np.asarray(row["trace"])
        abrasive_validation.append(dict(seed=row["seed"],end=tr[-1].tolist(),
            whole_range=[int(tr[:,0].min()),int(tr[:,0].max())],
            last6h_mean=float(tr[-720:,0].mean()),troughs=tr[361:].min(axis=0).tolist()))
    light_validation={}
    for name,rows in light.items():
        vals=[]
        for i,row in enumerate(rows):
            a=np.asarray(light["abrasive"][i]["founder_sample"])[:,:3].copy()
            a[:,0]=np.log(a[:,0])
            tr=np.asarray(row["trace"])
            vals.append(dict(seed=row["seed"],end=tr[-1].tolist(),last6h_mean=float(tr[-720:,0].mean()),
                full_range=[int(tr[:,0].min()),int(tr[:,0].max())],troughs=tr[361:].min(axis=0).tolist(),
                morph=morphology(row["adults"],a.std(axis=0),np.random.default_rng(327+row["seed"]))))
        light_validation[name]=vals
    result=dict(light=light_validation,light_rm=rm_window(light_pilot,light_plants),
                light_renewal=renewal_balance(light_pilot),abrasive_rm=rm_window(abrasive_pilot,abrasive_plants),
                abrasive_renewal=renewal_balance(abrasive_pilot),abrasive_long=abrasive_validation,contact=contact_summary,renewal=renewal_balance(pilot),field_assays=field,arms=summary,clone=clone_summary,replication=rep,extended=followup,rm=rm,certificate=cert,adversary=random_attack,fixtures=fixtures,
                benchmark=benches,siphons=siphons(),pilot_starts=[float(np.mean(np.asarray(v["trace"])[361:,0]))
                            for v in [starts[0],pilot,starts[1]]],sha256_uncompressed=raw_hash)
    figure(runs,extended,light["abrasive"])
    result["wall_s_including_compile"]=time.perf_counter()-started
    (HERE/"results.json").write_text(json.dumps(result,indent=2,allow_nan=False)+"\n")
    print("arm            mean N     range       final N          persistent")
    for name,rows in summary.items():
        print(f'{name:13} {np.mean([r["mean"] for r in rows]):7.2f}   '
              f'{min(r["lo"] for r in rows):4}–{max(r["hi"] for r in rows):4}   '
              f'{str([r["end"][0] for r in rows]):29} {sum(r["persistent"] for r in rows)}/6')
    print("24h endpoints", [r["end"][0] for r in followup])
    print("RM",round(rm["N"],2), "K",round(rm["K"],2),"Hopf",round(rm["Hopf"],2))
    print("Complete in",round(result["wall_s_including_compile"],2),"s")


if __name__=="__main__":
    main()
