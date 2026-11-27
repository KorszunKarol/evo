"""Global tissue-allocation feasibility, using primal grid points and dual interval bounds."""
from itertools import combinations
import numpy as np

ROLES = ("sprinter", "tank", "stalker", "refuge")


def requirements(lo, hi, scale):
    """Lower bounds on every required allocation for x=M^(1/3) in [lo,hi]."""
    run, tank, hunt, hide = scale
    armour = 1.6*tank/hi
    stiffness = 1 + 2*armour
    velocity = 12*run
    acceleration = max(.5, 6*run)
    yaw = 125*hunt
    drag = .018*stiffness
    # Forward speed (both force and power), acceleration, and yaw acceleration.
    muscle = np.maximum.reduce(np.broadcast_arrays(
        drag*velocity**2/48, drag*velocity**2*(velocity+.25)/(36*hi),
        acceleration*lo/48, yaw*.00464*lo**2*stiffness/(.12*48),
        (.25*acceleration+acceleration**2/120)/36,
        (.25*yaw*.00464*lo*stiffness/.12 + .00464*lo**2*yaw**2/120)/36))
    grip = .85*9.81
    demand = np.maximum.reduce(np.broadcast_arrays(
        drag*velocity**2/hi, acceleration, yaw*.00464*lo*stiffness/.12))
    # Throughput is linear in excess jaw line-load, and both enzymes occupy gut.
    plant_g_s = max(.5, 20*tank, 1.8*hide)
    animal_g_s = 3*hunt
    gut = (plant_g_s+animal_g_s)/(12*hi**3)
    jaw = np.maximum.reduce(np.broadcast_arrays(
        (.25/hi + 20*tank/(12*hi**2)) if tank else 0.,
        (.035/hi + 1.8*hide/(12*hi**2)) if hide else 0.,
        (.065/hi + 3*hunt/(12*hi**2)) if hunt else 0., .60*hunt/hi, .035/hi+.5/(12*hi**2)))
    eye = max(.04, .35*hunt, .30*hide)/hi**2
    basal_fraction = (1+eye+.4*gut)/hi**.75
    reserve = np.maximum(max(.018, .30*hide)*basal_fraction,
                         .00004*basal_fraction + 4*drag*velocity**2*(velocity+.25)/(.25*600000*hi))
    total = muscle + armour + gut + jaw + eye + reserve
    stress = np.maximum.reduce(np.broadcast_arrays(total, demand/grip, hide*lo))
    return stress, (muscle, armour, gut, eye, jaw, reserve)


def certify(weights, grid):
    left, right = grid[:-1], grid[1:]
    def bound(a, b, limit=1.):
        good, bad = 0., 4.
        for _ in range(34):
            mid = (good+bad)/2
            test, _ = requirements(a, b, mid*weights)
            if np.min(test) <= limit:
                good = mid
            else:
                bad = mid
        return good, bad
    point = np.cbrt(np.rint(1000*grid**3)/1000)
    primal, _ = bound(point, point, 1.-1e-7)
    _, dual = bound(left, right)
    stress, fractions = requirements(point, point, primal*weights)
    i = int(np.argmin(stress))
    allocation = np.array([np.broadcast_to(f, grid.shape)[i] for f in fractions])
    # Unspent mass can enter the reserve without degrading any endpoint.
    units=2**36
    allocation=np.ceil(allocation*units)/units
    allocation[0]+=8/units  # cover the rounded armour and jaw shares
    allocation[-1] += 1-allocation.sum()
    _, tank, hunt, hide = primal*weights
    plant = max(.5,20*tank,1.8*hide)
    return dict(lower=primal-1e-8, upper=dual+1e-8, mass=round(float(point[i]**3),3),
                fibre=plant/(plant+3*hunt),
                fractions=allocation.tolist())


def certificates():
    grid = np.geomspace(.175**(1/3), 85**(1/3), 3501)
    units = np.eye(4)
    solo = [certify(u, grid) for u in units]
    # Normalize primal demands by specialist upper bounds, dual demands by lower bounds.
    rows = {}
    for roles in [*combinations(range(4), 2), tuple(range(4))]:
        weights = units[list(roles)].sum(axis=0)
        witness = certify(weights*np.array([s["upper"] for s in solo]), grid)
        witness["upper"] = certify(weights*np.array([s["lower"] for s in solo]), grid)["upper"]
        rows["+".join(ROLES[i] for i in roles)] = witness
    return dict(specialists=dict(zip(ROLES, solo)), joint=rows)


def literal(mass, f, fibre):
    """Independent forward assays, with no access to the inverse solver."""
    muscle, shell, gut, eye, jaw, reserve = np.asarray(f).T
    x = np.cbrt(mass)
    aperture = eye*x**2
    drag = .018*x*x*(1+2*shell)
    force = np.minimum(.85*9.81*mass,48*muscle*x*x)
    basal = 6*mass**.75*(1+eye+.4*gut)
    power = 36*muscle*mass
    energy = 600000*reserve*mass
    arm = .12*x/(1+2*shell)
    inertia = .00464*mass*x*x
    def launch(force_accel, linear, quad):
        return np.minimum(force_accel,2*power/(linear+np.sqrt(linear**2+4*quad*power)))
    acceleration = launch(force/mass, .25*mass, mass/120)
    yaw = launch(force*arm/inertia, .25*inertia/arm, inertia/120)
    drive = np.minimum(power,np.maximum(0,energy/4-basal)*.25)
    v = np.minimum(np.cbrt(drive/drag),np.sqrt(drive/(.25*drag)))
    for _ in range(6):
        v -= (v*v*(v+.25)-drive/drag)/np.maximum(1e-100,v*(3*v+.5))
    v = np.minimum(v,np.sqrt(force/drag))
    def rate(load, enzyme):
        return np.minimum(12*gut*mass*enzyme,12*jaw*x*x*np.maximum(0,1-load/np.maximum(1.e-30,1000*jaw*x)))
    soft = rate(35,fibre)
    viable = ((acceleration>=.5-1e-9)&(aperture>=.04-1e-9)&
              (energy>=1800*basal*(1-1e-10))&(soft>=.5-1e-9))
    scores=np.array([np.minimum(v/12,acceleration/6),
                     np.minimum(shell*x/1.6,rate(250,fibre)/20),
                     np.minimum.reduce([jaw*x/.60,yaw/125,aperture/.35,rate(65,1-fibre)/3]),
                     np.minimum.reduce([1/x,aperture/.30,energy/(30000*basal),soft/1.8])])
    return scores*viable


def attack(c):
    # A second adversary samples forward mechanics across extreme sizes and simplex faces.
    rng=np.random.default_rng(9284)
    n=131072
    mass=np.exp(rng.uniform(np.log(.175),np.log(85),n))
    f=np.vstack((rng.dirichlet(np.full(6,.36),n//2),rng.dirichlet(np.ones(6),n//2)))
    phi=rng.random(n)
    optimum=np.array([v["upper"] for v in c["specialists"].values()])
    scores=literal(mass,f,phi)
    common=np.min(scores/optimum[:,None],axis=0)
    for group,w in (c["specialists"]|c["joint"]).items():
        indices=[ROLES.index(role) for role in group.split("+")]
        score=literal(np.array([w["mass"]]),np.array([w["fractions"]]),np.array([w["fibre"]]))[:,0]
        observed=min(score[indices]/(optimum[indices] if len(indices)>1 else 1))
        if observed+1e-8<w["lower"]:
            raise ValueError((group,observed,w))
    best=int(np.argmax(common))
    return dict(samples=n,random_lower=float(common[best]),sample_mass=float(mass[best]),
                checked_constructive_witnesses=len(c["specialists"])+len(c["joint"]))
