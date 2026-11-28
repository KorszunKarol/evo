"""Run from the repository root with python3 -B analysis/trophic_specialization/poc.py."""
import hashlib
import math
import random
import time
from collections import Counter

from arena import (ADULT, CAL, EVAL, LIFE, PLANT, ROUNDS, TISSUE, UJ,
                   Animal, Arena, Flora, Pool, basal, calibrate, capacity, debit,
                   ingestion, key, nearest, rates)
from bounds import certificates

YMEAT = 65+48*(ADULT/1000)**(1/3)
MEAT_DENSITY = 55.  # depleted, uncharged carcass for the isolated return assay
YPLANT = 74.


def contact_optima():
    jp,g,_ = rates(ADULT,YPLANT)
    jm,_,_ = rates(ADULT,YMEAT)
    rp,rm = min(jp,g),min(jm,g)
    vp,vm = 80-4*YPLANT/600, MEAT_DENSITY-4*YMEAT/600
    # Dimensionless odds p/(1-p) at which the two endpoint derivatives vanish.
    odds_low, odds_high = (vm/vp)*(rm/g)**2, (vm/vp)*(g/rp)**2
    low, high = odds_low/(1+odds_low), odds_high/(1+odds_high)
    print(f'reference jaw={jm:.6f} G={g:.6f} old plateau f<= {1-jm/g:.6f}')
    print(f'plant-access boundaries for depleted meat: {low:.6f}, {high:.6f}')
    fixtures = (low/2,(low+high)/2,(1+high)/2)
    for seed in EVAL:
        rng = random.Random(key(seed,'contacts'))
        ticket = [rng.random() for _ in range(3600)]  # one minute of independent access probes
        rows = []
        for p in fixtures:
            count = sum(u<p for u in ticket)
            winners = []
            for law in (False,True):
                def net(k):
                    f = k/1000
                    return (count*vp*ingestion(jp,g,f,law)
                            +(len(ticket)-count)*vm*ingestion(jm,g,1-f,law))
                winner = max(range(1001),key=net)
                winners.append(winner)
            rows.append(tuple(winners))
        assert rows[0][1]==0 and 0<rows[1][1]<1000 and rows[2][1]==1000
        assert rows[0][0]>0 and rows[2][0]<1000
        print(f'  {seed}: optimal plant share in thousandths, old/new {rows}')
    # Exact algebra tested against the finite-capacity forward law at both ends.
    for jaw in (0,jp,jm,2*g):
        for share in (0.,1.):
            assert ingestion(jaw,g,share,True)==ingestion(jaw,g,share,False)
        if jaw:
            assert all(ingestion(jaw,g,k/256,True)<ingestion(jaw,g,(k+1)/256,True)
                       for k in range(256))


def tick_trial(fibre, law, coupled, arrival, compete=True, hunter_gut=.16, hunter_jaw=.23,
               return_to_kill=True):
    """One financed predator, one victim, one independently arriving mouth and a fixed leaf lot."""
    hunters = [Animal(1,0,fibre,1.,ADULT,capacity(ADULT)*7//10,0),
               Animal(2,0,.25,0.,ADULT,capacity(ADULT)*7//10,0)]
    victim = Animal(3,0,.75,0.,ADULT,capacity(ADULT)*7//10,0)
    opening_g = sum(a.mass() for a in [*hunters,victim])
    opening_e = sum(a.energy() for a in [*hunters,victim])
    strike_trace = hashlib.sha256()
    flora = Flora(1,600)
    flora.fix(600,0)
    corpse = None
    heat = mineral = kill_tick = kill_cost = 0
    size = (ADULT/1000)**(1/3)
    load = 1000*hunter_jaw*size
    cut = 72*hunter_jaw*size**2*max(0.,1-YMEAT/load)
    gut = 72*hunter_gut*ADULT/1000
    for tick in range(1,3601):
        if corpse and corpse.grams and tick%1800==0:
            decay = (corpse.grams+12)//13
            heat += corpse.take(decay)
            mineral += decay
            flora.mineralize(decay)
        if victim:
            striker = hunters[0]
            service = ingestion(cut,gut,1-fibre,law) if coupled else cut
            n = striker.service(('K',3),service/60)
            cost = debit(n,YMEAT)
            if cost<=striker.charge and n:
                striker.charge -= cost
                heat += cost
                kill_cost += cost
                victim.wound += nearest((cost//4)*(1-YMEAT/load))
                if victim.wound>=19*ADULT*1000:
                    corpse = Pool(3,0,victim.mass(),victim.energy(),YMEAT,1)
                    victim = None
                    kill_tick = tick
        strike_trace.update(repr((tick, kill_cost, victim.wound if victim else None)).encode())
        # The killer's action on its kill tick is fully spent on striking.
        for a in hunters:
            if a.id==1 and (victim or tick==kill_tick or not return_to_kill):
                continue
            meat = corpse and corpse.grams and (a.id==1 or (compete and tick>=arrival))
            if meat:
                jaw,g,_ = (cut,gut,load) if a.id==1 else rates(ADULT,YMEAT)
                rate = ingestion(jaw,g,1-a.fibre,law)
                n = min(corpse.grams,a.service(('M',3),rate/60))
                cost = debit(n,YMEAT)
            elif a.id==2 and tick<arrival and flora.plants[0]:
                jaw,g,_ = rates(ADULT,YPLANT)
                n = min(flora.plants[0],a.service(('P',0),ingestion(jaw,g,a.fibre,law)/60))
                cost = debit(n,YPLANT)
            else:
                a.lock,a.carry = (),0.
                continue
            if n==0 or cost>a.charge:
                continue
            e = corpse.take(n) if meat else flora.take(0,n)
            if meat and a.id==1:
                a.own += e
            elif meat:
                a.other += e
            else:
                a.plant += e
            a.charge -= cost
            absorbed = min(capacity(a.soma)-a.charge,e)
            a.charge += absorbed
            a.food += n
            heat += cost+e-absorbed
        live = hunters if victim is None else [*hunters,victim]
        for a in live:
            upkeep = (basal(a.soma) if a.id!=1 else
                      .75*6*(a.soma/1000)**.75*(1+.08+.4*hunter_gut))
            d = min(a.charge,math.ceil(upkeep*UJ/60))
            a.charge -= d
            heat += d
        pool_g,pool_e = (corpse.grams,corpse.energy) if corpse else (0,0)
        assert opening_g+flora.export == sum(a.mass() for a in live)+pool_g+mineral
        assert opening_e+PLANT*flora.export == sum(a.energy() for a in live)+pool_e+heat
        assert flora.residual()==(0,0,0,0)
    return kill_tick,kill_cost,hunters[0].own,hunters[1].other,strike_trace.hexdigest()


def assays():
    ref = rates(ADULT,YMEAT)
    print('fibre     old meat   new meat    old leaf    new leaf')
    for f in (0,.01,.25,.5,.75,.99,1.):
        j,g,_=ref
        jp,_,_=rates(ADULT,YPLANT)
        print(f'{f:5.2f}  '+ ' '.join(f'{v:10.4f}' for v in
              (ingestion(j,g,1-f,False),ingestion(j,g,1-f,True),
               ingestion(jp,g,f,False),ingestion(jp,g,f,True))))
    print('60 Hz 60 s assay, kill tick (0 = censored), strike debit J, own/other gross kJ')
    for law,coupled in ((0,1),(0,0),(1,1),(1,0)):
        r = tick_trial(.75,law,coupled,1800)
        print(f'  law={law} coupled={coupled}: {r[0]} {r[1]/UJ:.3f} {r[2]/(1000*UJ):.3f} {r[3]/(1000*UJ):.3f}')
    expected = tick_trial(0,True,False,1800)
    for f in (0,.25,.5,.75,1.):
        r = tick_trial(f,True,False,1800)
        assert r[:2]==expected[:2] and r[4]==expected[4]
    cheat = tick_trial(0,True,False,3601,hunter_gut=0.)
    assert 0<cheat[0]<3600 and cheat[1]>0 and cheat[2]==0
    print(f'  zero-gut striker kills on tick {cheat[0]}, spends {cheat[1]/UJ:.3f} J, ingests 0 uJ')
    # Halting geometric contact after the kill receives no automatic energy award.
    lost = tick_trial(.25,True,False,1,return_to_kill=False)
    assert lost[0]==expected[0] and lost[2]==0 and lost[3]>0
    print(f'  vacated kill: hunter {lost[2]} uJ, other mouth {lost[3]/(1000*UJ):.3f} kJ')
    # Simultaneous plant and carcass under the current Flora-first scheduling and lock logic.
    # This models the source ownership in isolation, not the spatial search or plant growth.
    for f in (0,.01):
        a = Animal(1,0,f,0,ADULT,capacity(ADULT),0)
        plant_lock = 0
        stock = 600
        meat_g = 0
        for _ in range(1200):
            if stock:
                plant_lock = 42
                stock -= min(stock,a.service(('P',42),ingestion(*rates(ADULT,YPLANT)[:2],f,True)/60))
            if not plant_lock:
                meat_g += a.service(('M',3),ingestion(*ref[:2],1-f,True)/60)
        assert meat_g==0
        print(f'  co-located, Flora first: f={f:.2f} gets {600-stock} plant g, {meat_g} meat g in 20 s')


def reproductive_witnesses():
    # Reciprocal substrate exposure of initially adult, empty-brood animals.
    # Every meat chamber opens with exactly one finite equal-size prey or its carcass.
    print('funded first brood in isolated contact chambers: leaf/meat kJ, births, brood and elapsed simulated seconds')
    for source, fibre in (('leaf control',.01),('own kill',.01),('carrion',.01),
                          ('leaf',.99),('alternating',.50)):
        arena = Arena(CAL,2)
        a = Animal(1,0,fibre,0.,ADULT,capacity(ADULT)*7//10,0)
        victim = Animal(2,0,.75,0.,ADULT,capacity(ADULT)*7//10,0,site=1)
        arena.live = {1:a}
        arena.open_g, arena.open_e = a.mass(),a.energy()
        if source in ('own kill','carrion','alternating'):
            arena.live[2] = victim
            arena.open_g += victim.mass()
            arena.open_e += victim.energy()
            if source!='own kill':
                arena.death(victim,0)
        arena.flora.fix(math.ceil(72*.16*ADULT/1000*LIFE),0)
        arena.audit()
        for epoch in range(math.ceil(LIFE/30)):
            seconds = 30.
            for c in list(arena.pools.values()):
                if epoch:
                    decay = (c.grams+12)//13
                    arena.heat += c.take(decay)
                    arena.mineral += decay
                    arena.flora.mineralize(decay)
                    if not c.grams:
                        del arena.pools[c.id]
            a.site = int(source in ('own kill','carrion') or (source=='alternating' and epoch%2))
            if 2 in arena.live:
                seconds = arena.attack(a,victim,seconds,True,False)
            if seconds:
                arena.feed(a,seconds,0,[c for c in arena.pools.values() if c.site==a.site],True)
            arena.develop(a,epoch)
            arena.audit()
            if a.births or a.id not in arena.live:
                break
        assert bool(a.births) == (source!='leaf control')
        print(f'  {source:12s} f={fibre:.2f}, P={a.plant/(1000*UJ):.2f}, '
              f'M={(a.own+a.other)/(1000*UJ):.2f}, births={a.births}, brood_g={a.brood}, '
              f'seconds={(1+epoch)*30}, parent_charge_J={a.charge/UJ:.1f}')


def attack_search():
    # Attack a fixed 1.85 kg reference from permanent contact. Relax locomotion, permit zero gut.
    # Bound individual whole-gram service at 60 Hz, and book basal + cutting from funded reserve.
    hp = 19*ADULT*1000
    best = None
    for kg in (.125,.25,.5,1,2,4,8,16,32,64):
        x = kg**(1/3)
        for k in range(1,256):
            j = k/256
            load = 1000*j*x
            if load <= YMEAT:
                continue
            cut = 72*j*x*x*(1-YMEAT/load)
            lower_j = 4*(hp-1800)/(1-YMEAT/load)
            if best and lower_j >= best[0]:
                continue
            charge = int(kg*1000*(1-j)*600*UJ*.7)
            upkeep = math.ceil(.75*6*kg**.75*UJ/60)
            carry = 0.
            cost = wound = 0
            for tick in range(1,3601):
                carry += cut/60
                n = int(carry)
                carry -= n
                d = debit(n,YMEAT)
                if charge < d+upkeep:
                    break
                cost += d
                charge -= d+upkeep
                wound += nearest((d//4)*(1-YMEAT/load))
                if wound>=hp:
                    row = (cost,kg,k,tick)
                    best = min(best,row) if best else row
                    break
    # Each positive cut can round injury upward at most half a microjoule.
    lower = 4*(hp-.5*3600)/(1-YMEAT/4000)
    assert best and lower<=best[0]
    print(f'attack-only adversary: strike work lower bound {lower/UJ:.5f} J, '
          f'funded witness {best[0]/UJ:.5f} J, kg={best[1]} jaw={best[2]}/256, '
          f'reserve=1-jaw, kill tick={best[3]}')
    # At zero match a living jaw can injure, while no meal can replenish it.
    for kg in (.125,1.85,64):
        for y in (38.,74.,YMEAT):
            jaw,gut,_ = rates(1000*kg,y)
            assert ingestion(jaw,0,1,True)==ingestion(0,gut,1,True)==0
            assert debit(1,y)>0
    # Physically separated identical mouths with a fixed total soma, per-kg production.
    print('reference 1.85 kg split into identical units: n, kg/unit, meat g/s per total kg')
    for n in (1,2,4,8,16,32):
        mass = ADULT/n
        jaw,gut,_ = rates(mass,YMEAT)
        print(f'  {n:2d} {mass/1000:.5f} {n*ingestion(jaw,gut,1,True)/(ADULT/1000):.5f}')


def populations(sites):
    print(f'held-out populations at {ROUNDS*30}s; per seed N / H,O,K,S / established K,S in last census')
    treatments = ((False,True,True),(False,False,True),(True,True,True),
                  (True,False,True),(True,False,False))
    for law,coupled,stay in treatments:
        totals = Counter()
        rows = []
        for seed in EVAL:
            n,births,kills,roles,established,digest = Arena(seed,sites).run(law,coupled,stay)
            rows.append((n,roles[:4],established[-1][2:4]))
            totals.update(births=births,kills=kills,
                          four=int(all(all(v>0 for v in row[:4]) for row in established)),
                          any_four=int(all(v>0 for v in roles[:4])), extinct=int(n==0))
            if law and not coupled and stay:
                parallel = Arena(seed,sites).run(law,coupled,stay,workers=4)
                assert parallel == (n,births,kills,roles,established,digest)
        print(f'  law={int(law)} coupled={int(coupled)} stay={int(stay)} {dict(totals)}')
        print('    ',rows)


def retention_followup(sites):
    extra = [key('trophic-hold-blind',i) for i in range(6)]
    print('follow-up contact continuity, each row: population, all four established, '
          'own-kill kJ/deposited kJ across follow-up seeds')
    for hold in (False,True):
        rows = []
        eaten = deposits = 0
        for seed in extra:
            a = Arena(seed,sites)
            n,_,_,roles,established,_ = a.run(True,False,hold=hold)
            eaten += a.self_eaten
            deposits += a.kill_deposits
            rows.append((n,roles[:4],int(all(all(v>0 for v in row[:4]) for row in established))))
        print(f'  hold={int(hold)} {rows} pooled own={eaten/(1000*UJ):.2f} / '
              f'{deposits/(1000*UJ):.2f} kJ ({eaten/deposits:.4%})')


def main():
    start = time.monotonic()
    sites,p = calibrate()
    print(f'calibration seed={CAL}, cells={sites}, neighbor frequency={p:.6f}, '
          f'life={LIFE:.3f}s, target replacement={ADULT/LIFE:.4f} g/s')
    certificates()
    contact_optima()
    assays()
    reproductive_witnesses()
    attack_search()
    populations(sites)
    retention_followup(sites)
    print(f'PASS exact tick/round ledgers; full population trace 1 vs 4 workers on six seeds; '
          f'elapsed {time.monotonic()-start:.3f}s')


if __name__=='__main__':
    main()
