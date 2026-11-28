"""Finite-inventory contact chambers, with an explicit 30-second well-mixed encounter approximation."""
import hashlib
import math
import random
from concurrent.futures import ThreadPoolExecutor
from dataclasses import astuple, dataclass

from bounds import docking

UJ = 1_000_000
PLANT, TISSUE, BUILD = 80*UJ, 55*UJ, 55*UJ*5//4
ADULT, BIRTH = 1850, 1480  # 0.8 is the midpoint of the founder's 0.7..0.9 juvenile range.
INTERVAL, FOUNDERS = 30, 60
LIFE = 900*(ADULT/1000)**.25
ROUNDS = math.ceil(2*LIFE/INTERVAL)
EVAL = tuple(int.from_bytes(hashlib.sha256(f'trophic-blind-{i}'.encode()).digest()[:4],'big')
             for i in range(6))
CAL = 20261128


def nearest(x):
    return math.floor(x+.5)


def debit(n, resistance):
    return 4*nearest(n*resistance*UJ/600)


def capacity(soma):
    return soma*90*UJ  # 600 J/g * .15 reserve


def basal(soma, brood=0):
    return .75*(6*(soma/1000)**.75*(1+.08+.4*.16) + 3*brood/1000)


def rates(soma, resistance):
    x = (soma/1000)**(1/3)
    load = 230*x
    jaw = 72*.23*x*x*max(0., 1-resistance/load)
    return jaw, 72*.16*soma/1000, load


def ingestion(jaw, gut, share, law):
    return docking(jaw, gut, share) if law else min(jaw, gut*share)


def calibrate():
    # Locate one mean competing animal per well-mixed contact cell on one seed.
    # Match the probability of a nonempty Poisson(1) neighbor set.
    candidates = [FOUNDERS-4, FOUNDERS-2, FOUNDERS, FOUNDERS+2, FOUNDERS+4]
    samples = [random.Random(CAL+i).random() for i in range(128*FOUNDERS)]
    scores = []
    for sites in candidates:
        hits = 0
        for start in range(0,len(samples),FOUNDERS):
            occupancy = [0]*sites
            for u in samples[start:start+FOUNDERS]:
                occupancy[int(sites*u)] += 1
            hits += sum(n for n in occupancy if n>1)
        p = hits/len(samples)
        scores.append((abs(p-(1-math.exp(-1))),sites,p))
    _, sites, p = min(scores)
    return sites, p


@dataclass
class Animal:
    id: int
    generation: int
    fibre: float
    attack: float
    soma: int
    charge: int
    age: int
    site: int = 0
    brood: int = 0
    food: int = 0
    wound: int = 0
    plant: int = 0
    own: int = 0
    other: int = 0
    births: int = 0
    lock: tuple = ()
    carry: float = 0.

    def service(self, target, amount):
        if self.lock != target:
            self.lock, self.carry = target, 0.
        total = self.carry + amount
        grams = int(total)
        self.carry = total-grams
        return grams

    def mass(self):
        return self.soma+self.brood+self.food

    def energy(self):
        return (self.soma+self.brood)*TISSUE+self.charge

    def role(self):
        meat = self.own+self.other
        total = self.plant+meat
        if total == 0:
            return 'unfed'
        if 10*meat < total:
            return 'H'
        if 10*meat <= 9*total:
            return 'O'
        if self.own == self.other:
            return 'tie'
        return 'K' if self.own>self.other else 'S'


@dataclass
class Pool:
    id: int
    site: int
    grams: int
    energy: int
    y: float
    killer: int

    def take(self, n):
        assert 0 <= n <= self.grams and self.grams>0
        e = self.energy*n//self.grams
        self.energy -= e
        self.grams -= n
        return e


class Flora:
    """Atom-vector fixture, one nutrient-equivalent lot. Sun and mineral inputs have separate ledgers."""
    def __init__(self, sites, flux):
        stock = (ROUNDS+1)*flux
        self.air, self.n, self.water = 4*stock,stock,stock
        self.opening = (self.air,self.n,self.water,0)
        self.plants = [0]*sites
        self.sun = self.returned = self.export = 0

    def fix(self, n, site):
        assert n <= min(self.air//4,self.n,self.water)
        self.air -= 4*n
        self.n -= n
        self.water -= n
        self.sun += 4*n
        self.plants[site] += n

    def take(self, site, n):
        assert 0 < n <= self.plants[site]
        self.plants[site] -= n
        self.export += n
        return PLANT*n

    def mineralize(self, n):
        self.n += n
        self.returned += n

    def residual(self):
        p = sum(self.plants)
        current = (self.air+4*p,self.n+p,self.water+p,4*p)
        inputs = (0,self.returned,0,self.sun)
        out = self.export
        return tuple(a+i-b-o for a,i,b,o in zip(self.opening,inputs,current,(4*out,out,out,4*out)))


def key(*fields):
    return int.from_bytes(hashlib.blake2b(repr(fields).encode(),digest_size=8).digest(),'big')


def contacts(seed, epoch, ids, sites):
    result = []
    for i in ids:
        rng = random.Random(key(seed,epoch,i))
        result.append((rng.random(),i,rng.randrange(sites),rng.random(),
                       rng.getrandbits(32),rng.getrandbits(32),INTERVAL*rng.random()))
    return result


class Arena:
    def __init__(self, seed, sites):
        self.seed, self.sites = seed, sites
        self.live, self.pools = {}, {}
        for i in range(1,FOUNDERS+1):
            rng = random.Random(key(seed,'founder',i))
            self.live[i] = Animal(i,0,rng.random(),rng.random(),ADULT,capacity(ADULT)*7//10,
                                  rng.randrange(int(LIFE)))
        self.open_g = sum(a.mass() for a in self.live.values())
        self.open_e = sum(a.energy() for a in self.live.values())
        self.flux = nearest(FOUNDERS*ADULT*INTERVAL/LIFE)
        self.flora = Flora(sites,self.flux)
        self.heat = self.mineral = self.forage = 0
        self.births = self.kills = 0
        self.kill_deposits = self.self_eaten = 0
        self.trace = hashlib.sha256()

    def death(self, a, killer):
        surface = 65+48*(a.soma/1000)**(1/3)
        self.pools[a.id] = Pool(a.id,a.site,a.mass(),a.energy(),surface,killer)
        del self.live[a.id]
        self.kills += int(killer != 0)
        if killer:
            self.kill_deposits += a.energy()

    def audit(self):
        mass = sum(a.mass() for a in self.live.values())+sum(c.grams for c in self.pools.values())
        energy = sum(a.energy() for a in self.live.values())+sum(c.energy for c in self.pools.values())
        assert (self.open_g+self.forage-self.mineral-mass,
                self.open_e+self.forage*PLANT-self.heat-energy) == (0,0)
        assert self.flora.residual() == (0,0,0,0)
        assert self.flora.export==self.forage and self.flora.returned==self.mineral

    def digest(self, epoch):
        animals = [vars(self.live[i]) for i in sorted(self.live)]
        pools = [astuple(self.pools[i]) for i in sorted(self.pools)]
        self.trace.update(repr((epoch,animals,pools,vars(self.flora),self.heat,self.mineral,
                                self.forage,self.births,self.kills,self.kill_deposits,self.self_eaten)).encode())

    def renew(self, epoch):
        if epoch:
            for p in list(self.pools.values()):
                n = (p.grams+12)//13
                self.heat += p.take(n)
                self.mineral += n
                self.flora.mineralize(n)
                if p.grams == 0:
                    del self.pools[p.id]
        # Alternating productive and bare sites. No consumer is assigned to a habitat.
        sites = list(range(0,self.sites,2))
        for k in range(len(sites)):
            site = sites[(k+epoch)%len(sites)]
            self.flora.fix(self.flux//len(sites)+int(k < self.flux%len(sites)),site)

    def feed(self, a, seconds, pick, stocks, law, hold=False):
        missing = ADULT+BIRTH-a.soma-a.brood-a.food
        room = capacity(a.soma)-a.charge
        if room==0 and missing<=0:
            a.lock,a.carry = (),0.
            return
        options = [p for p in stocks if p.grams]
        if self.flora.plants[a.site]:
            options.append(None)
        if not options or seconds<=0:
            a.lock,a.carry = (),0.
            return
        p = options[pick%len(options)]
        if hold:
            for candidate in options:
                target = ('P',a.site) if candidate is None else ('M',candidate.id)
                if a.lock==target:
                    p = candidate
                    break
        y, share = (74.,a.fibre) if p is None else (p.y,1-a.fibre)
        jaw,gut,_ = rates(a.soma,y)
        target = ('P',a.site) if p is None else ('M',p.id)
        q = ingestion(jaw,gut,share,law)
        offered = a.service(target, q*seconds)
        stock = self.flora.plants[a.site] if p is None else p.grams
        density = PLANT if p is None else p.energy/p.grams
        net = density-4*y*UJ/600
        want = max(missing, math.ceil(room/net) if net>0 else stock)
        n = min(stock,offered,want)
        cost = debit(n,y)
        if n<=0 or cost>a.charge:
            return
        if p is None:
            energy = self.flora.take(a.site,n)
            a.plant += energy
            self.forage += n
        else:
            energy = p.take(n)
            if p.killer==a.id:
                a.own += energy
                self.self_eaten += energy
            else:
                a.other += energy
            if p.grams==0:
                del self.pools[p.id]
        a.charge -= cost
        absorbed = min(capacity(a.soma)-a.charge,energy)
        a.charge += absorbed
        a.food += n
        self.heat += cost+energy-absorbed

    def attack(self, a, victim, seconds, law, coupled):
        y = 65+48*(victim.soma/1000)**(1/3)
        jaw,gut,load = rates(a.soma,y)
        speed = ingestion(jaw,gut,1-a.fibre,law) if coupled else jaw
        if speed<=0:
            return 0.
        wound_g = y*UJ/600*(1-y/load)
        hp = 19000*(victim.soma+victim.brood)-victim.wound
        target = ('K',victim.id)
        carry = a.carry if a.lock==target else 0.
        lethal = max(1, math.ceil(hp/wound_g))
        used = min(seconds, (lethal-carry)/speed)
        if (lethal-carry)/speed <= seconds:
            n = lethal
            a.lock,a.carry = target,0.
        else:
            n = a.service(target, used*speed)
        cost = debit(n,y)
        if cost>a.charge:
            return 0.
        a.charge -= cost
        self.heat += cost
        victim.wound += nearest((cost//4)*(1-y/load))
        if victim.wound >= 19000*(victim.soma+victim.brood):
            self.death(victim,a.id)
            return seconds-used
        return 0.

    def develop(self, a, epoch):
        cost = min(a.charge, math.ceil(basal(a.soma,a.brood)*INTERVAL*UJ))
        a.charge -= cost
        self.heat += cost
        a.age += INTERVAL
        if a.age>=LIFE or not a.charge:
            self.death(a,0)
            return
        build = min(max(0,(a.charge-capacity(a.soma)//10)//BUILD),
                    a.food, ADULT+BIRTH-a.soma-a.brood)
        a.food -= build
        a.charge -= build*BUILD
        self.heat += build*(BUILD-TISSUE)
        soma = min(build,ADULT-a.soma)
        a.soma += soma
        a.brood += build-soma
        endowment = capacity(BIRTH)*35//100
        if a.brood==BIRTH and a.charge-endowment>=capacity(a.soma)//10:
            a.brood = 0
            a.charge -= endowment
            a.births += 1
            child_id = key('child',a.id,a.births)
            rng = random.Random(key(self.seed,epoch,child_id))
            def inherit(trait):
                shift = rng.gauss(0.,.2) if rng.random()<.2 else 0.
                return min(1.,max(0.,trait+shift))
            assert child_id not in self.live and child_id not in self.pools
            self.live[child_id] = Animal(child_id,a.generation+1,inherit(a.fibre),inherit(a.attack),
                                         BIRTH,endowment,0,site=a.site)
            self.births += 1

    def census(self, established):
        roles = [a.role() for a in self.live.values() if not established or (a.generation and a.births)]
        return tuple(roles.count(c) for c in ('H','O','K','S','unfed','tie'))

    def run(self, law, coupled, stay=True, workers=1, hold=False):
        self.audit()
        pool = ThreadPoolExecutor(max_workers=workers) if workers>1 else None
        established = []
        try:
            for epoch in range(ROUNDS):
                self.renew(epoch)
                ids = sorted(self.live)
                chunks = [ids[s:s+16] for s in range(0,len(ids),16)]
                if pool:
                    futures = [pool.submit(contacts,self.seed,epoch,c,self.sites) for c in chunks]
                    proposals = [p for f in reversed(futures) for p in f.result()]
                else:
                    proposals = [p for c in chunks for p in contacts(self.seed,epoch,c,self.sites)]
                if hold:
                    updated = []
                    for priority,i,site,drive,opponent,pick,seconds in proposals:
                        a = self.live[i]
                        hungry = a.charge < capacity(a.soma) or a.mass() < ADULT+BIRTH
                        leaf = a.lock==('P',a.site) and self.flora.plants[a.site] and a.fibre>0
                        carrion = (a.lock[:1]==('M',) and a.lock[1] in self.pools and a.fibre<1
                                   and self.pools[a.lock[1]].site == a.site)
                        if hungry and (leaf or carrion):
                            site = a.site
                        updated.append((priority,i,site,drive,opponent,pick,seconds))
                    proposals = updated
                proposals.sort()
                occupants = [[] for _ in range(self.sites)]
                stocks = [[] for _ in range(self.sites)]
                for p in self.pools.values():
                    stocks[p.site].append(p)
                for _,i,site,*_ in proposals:
                    self.live[i].site = site
                    occupants[site].append(i)
                for _,i,site,drive,opponent,pick,seconds in proposals:
                    a = self.live.get(i)
                    if a is None:
                        continue
                    peers = [j for j in occupants[site] if j!=i and j in self.live]
                    if peers and drive<a.attack:
                        v = self.live[peers[opponent%len(peers)]]
                        left = self.attack(a,v,seconds,law,coupled)
                        if v.id not in self.live:
                            stocks[site].append(self.pools[v.id])
                        if left and stay:
                            self.feed(a,left,pick,stocks[site],law,hold)
                    else:
                        self.feed(a,seconds,pick,stocks[site],law,hold)
                for i in ids:
                    if i in self.live:
                        self.develop(self.live[i],epoch)
                self.audit()
                self.digest(epoch)
                if epoch>=ROUNDS-2:
                    established.append(self.census(True))
        finally:
            if pool:
                pool.shutdown()
        return (len(self.live),self.births,self.kills,self.census(False),tuple(established),self.trace.hexdigest())
