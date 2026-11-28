"""A seasonal common garden with four connected feeding grounds and integer stores."""
import hashlib
from concurrent.futures import ThreadPoolExecutor

import numpy as np

from physics import FOUNDER, HI, LO, express, oral_rate

MASS = 8000
START = 12_000_000 * MASS  # 12 J/g neonate charge
TISSUE = 55_000_000
PLANT = 80_000_000
SECONDS = 2300
ROUNDS = 48
SUPPLY = 410_000  # grams per site per season, including prey in the corridor


def mutate(rows, rng):
    changes = rng.random(rows.shape) < .16
    delta = rng.normal(0, .13, rows.shape) * (HI-LO)
    rows += changes * delta
    rows[:, 0] = np.rint(rows[:, 0])
    masks = rows[:, 9::5]
    masks[:] = np.where(rng.random(masks.shape) < .045, 1 - np.rint(masks), np.rint(masks))
    np.clip(rows, LO, HI, out=rows)


def season_offers(rows, sites, mode, hazards):
    expressed = express(rows)
    p = expressed if mode in ('coupled', 'flat') else express(
        np.broadcast_to(FOUNDER, rows.shape), old=mode == 'baseline')
    if mode == 'flat':
        sites = np.zeros_like(sites)
    h, v, w = p['height'], p['land'], p['swim']
    # A fixed bout of handling followed by a trip to the next patch. A mobile
    # prey packet escapes until closing speed becomes positive.
    pursuit = np.maximum(v - 2.3, 0)
    durations = np.choose(sites, [5/np.maximum(v,.001), 3/np.maximum(v,.001),
                                  6/np.maximum(pursuit,.001), 6/np.maximum(w,.001)])
    resistance = np.choose(sites, [110., 38., 95., 60.])
    mouth = oral_rate(p, resistance, np.where(sites == 2, .25, .75))
    # Each tree has a low tier with 1/4 of the food contact time (fallen fruit).
    access = np.where(sites == 1, .25+.75*(h >= float(np.float32(.55))), 1.)
    access *= np.where(sites == 2, pursuit > 0, h >= float(np.float32(.05)))
    # meadow stalker has one contact opportunity per season; kill is sent to carrion.
    killed = (sites == 0) & (hazards < .65*np.maximum(0,1-p['defense']/240))
    handling = 3.0
    time = SECONDS*handling/(handling+durations)
    offered = np.floor(mouth*access*time).astype(np.int64)
    speed = np.where(sites == 3,w,v)
    drag = np.where(sites == 3,p['wet_drag'],p['dry_drag'])
    cost = (p['basal']*SECONDS + (SECONDS-time)*drag*speed**2*(speed+.25)/.25)
    # The search itinerary can use at most its startup charge before first food.
    # Feed / move in repeated bouts, reserving first-bout funding before granting service.
    offered[(cost/(SECONDS/(handling+durations)) * 1e6 > START) | killed] = 0
    return offered, np.rint(cost*1e6).astype(np.int64), resistance, expressed


def run(seed, mode, workers=1, engine_cost=False):
    rng = np.random.default_rng(seed)
    rows = np.tile(FOUNDER,(96,1))
    sites = np.arange(len(rows)) % 4
    # The finite feeding reservoir includes every future season's supply.
    prey_site = 2 if mode != 'flat' else -1
    densities = np.where(np.arange(4)==prey_site,TISSUE,PLANT)
    stock = np.full(4,SUPPLY*ROUNDS,dtype=np.int64)
    initial_g = int(stock.sum()) + MASS*len(rows)
    initial_e = int(stock@densities) + (MASS*TISSUE+START)*len(rows)
    carrion_g = carrion_e = waste_g = heat = 0
    exported_plant = 0
    local = np.ones(len(rows), dtype=bool)
    pedigree = []
    traces = []
    digest = hashlib.sha256()
    pool = ThreadPoolExecutor(workers) if workers > 1 else None
    for season in range(ROUNDS):
        hazards = rng.random(len(rows))
        def batch(i):
            s = slice(i,i+48)
            return season_offers(rows[s], sites[s], mode, hazards[s])
        offsets = range(0,len(rows),48)
        results = list(pool.map(batch,offsets) if pool else map(batch,offsets))
        if not results:
            break
        want,cost,res = [np.concatenate([r[i] for r in results]) for i in range(3)]
        traits = np.column_stack([np.concatenate([r[3][key] for r in results])
                                  for key in ('height','hip','tail','land','swim','defense')])
        if season in (ROUNDS-10,ROUNDS-1):
            traces.append(np.array([traits[(sites==j)&local].mean(0) if ((sites==j)&local).sum() >= 5
                                    else np.full(6,np.nan) for j in range(4)]))
        demand = np.bincount(sites,weights=want,minlength=4).astype(np.int64)
        grams = want*np.minimum(demand,SUPPLY)[sites]//np.maximum(1,demand[sites])
        taken = np.bincount(sites,weights=grams,minlength=4).astype(np.int64)
        stock -= taken
        exported_plant += int(taken[densities==PLANT].sum())
        available = START + grams*densities[sites]
        cut = np.rint(grams*res/600*1e6).astype(np.int64)
        paid = np.minimum(available,cost + (4 if engine_cost else 1)*cut)
        charge = available-paid
        construction = MASS*TISSUE*(5 if engine_cost else 4)//4
        kids = np.minimum(grams//MASS,charge//(construction+START))
        heat += int(paid.sum())
        waste_g += int((grams-kids*MASS).sum())
        carrion_g += len(rows)*MASS
        remaining = charge-kids*(construction+START)
        stored = np.minimum(remaining, MASS*90_000_000)
        heat += int((remaining-stored+kids*(construction-MASS*TISSUE)).sum())
        carrion_e += int((MASS*TISSUE+stored).sum())
        parents = np.repeat(np.arange(len(rows)),kids)
        rows = rows[parents]
        sites = sites[parents]
        if season == ROUNDS-2:
            parental = traits[parents,0]
        mutate(rows,rng)
        if season == ROUNDS-2 and len(rows)>2:
            child = express(rows)['height']
            if np.std(parental)*np.std(child)>0:
                pedigree = [float(np.corrcoef(parental,child)[0,1])]
        move = rng.random(len(rows)) < .04
        birthplace = sites.copy()
        sites[move] = rng.integers(0,4,move.sum())
        local = sites == birthplace
        living_e = (MASS*TISSUE+START)*len(rows)
        assert int(stock.sum())+carrion_g+waste_g+len(rows)*MASS == initial_g
        assert int(stock@densities)+carrion_e+heat+living_e == initial_e
        # Flora boundary: standing plant lots + cumulative exported atoms.
        assert np.array_equal((int(stock[densities==PLANT].sum())+exported_plant)*np.array([4,1,1,4]),
                              SUPPLY*ROUNDS*int((densities==PLANT).sum())*np.array([4,1,1,4]))
        assert min(stock)>=0 and min(carrion_g,carrion_e,heat,waste_g)>=0
        for array in (rows, sites, stock, [heat,carrion_g,carrion_e,waste_g]):
            digest.update(np.asarray(array).tobytes())
    if pool:
        pool.shutdown()
    return traces,pedigree,digest.hexdigest(),np.bincount(sites,minlength=4)
