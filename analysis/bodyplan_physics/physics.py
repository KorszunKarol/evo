"""Batch expression. Rows are independent bodies. All lengths after development are metres."""
import numpy as np

# Each row: segment count, neck, tail, armour, mouth, then 8 (length, girth,
# leg length, leg diameter, pair present) tuples. Inactive slots stay heritable.
LO = np.array([1, 0, 0, 0, .1] + [.06, .06, .04, .015, 0] * 8)
HI = np.array([8, .8, .9, 1, 1] + [.6, .6, 1.2, .15, 1] * 8)
FOUNDER = np.array([2, .42, .32, .65, .78] + [.29, .21, .48, .07, 1] * 8)
REF = np.array([.30, .08, .16, .08, .23, .15])
PI = np.pi


def allocate(f):
    units = 2**36
    shares = np.atleast_2d(f)
    ideal = shares / shares.sum(1)[:, None] * units
    counts = np.floor(ideal).astype(np.int64)
    ranks = np.argsort(np.argsort(-(ideal-counts),axis=1,kind="stable"),axis=1)
    counts += ranks < (units-counts.sum(1))[:, None]
    return counts/units


def speed(force, power, drag):
    v = np.minimum(np.cbrt(power / drag), np.sqrt(power / (.25*drag)))
    for _ in range(5):
        v -= v * (v + .25) / (3 * v + .5) - (power / drag) / np.maximum(v * (3 * v + .5), 1e-100)
    return np.minimum(v, np.sqrt(force / drag))


def express(rows, grams=8000, f=REF, brood=0, old=False):
    m = np.broadcast_to(np.asarray(grams) * .001, len(rows))
    b = .001 * brood
    x = np.cbrt(m)
    mu, shell, gut, eye, jaw, reserve = np.broadcast_to(f, (len(rows), 6)).T
    n, neck, tail, armor, mouth = rows[:, :5].T
    l, d, leg, dia, present = rows[:, 5:].reshape(-1, 8, 5).transpose(2, 0, 1)
    active = np.arange(8) < n[:, None]
    feet = active & (present > .5)
    l = l * active
    leg = leg * feet
    dia = np.maximum(dia, leg / 12) * feet
    dn = np.maximum(.40 * d[:, 0], neck / 8)
    dt = np.maximum(.32 * d[:, 0], tail / 12)
    head = .35 * d[:, 0]
    cylinder = PI / 4
    trunk = cylinder * d**2 * l
    legs = cylinder * dia**2 * leg * 2
    vn, vt = cylinder * dn**2 * neck, cylinder * dt**2 * tail
    vh = 4 * PI / 3 * head**3
    vol = trunk.sum(1) + legs.sum(1) + vn + vt + vh
    s = np.cbrt(m / (1000 * vol))
    # Central brood expands trunk radii only.
    wide = np.sqrt(1 + b / (1000 * trunk.sum(1) * s**3))
    diam = d * wide[:, None]
    width = (diam * active).max(1)
    L = l.sum(1)
    hip = .9 * np.where(feet.any(1), np.min(np.where(feet, leg, np.inf), axis=1), 0)
    neck_x = L + .8 * neck
    ux = L[:, None] - np.cumsum(l, axis=1) + .5 * l
    # Primitive COM + second moments. Legs use two equal sagittal links per leg.
    masses = np.column_stack((trunk * wide[:, None]**2, legs, vn, vt, vh))
    bend = .5*np.sqrt(np.maximum(0, leg**2 - hip[:, None]**2))
    along = 2*bend/np.maximum(leg, 1e-100)
    centres = np.column_stack((ux, ux+.5*bend, L + .4 * neck, -.5 * tail, neck_x + head))
    com = (masses * centres).sum(1) / masses.sum(1)
    var = np.column_stack((l*l/12 + diam**2/16, (diam/2)**2 + bend**2/12 + (2-along**2)*dia**2/16,
                           (.8*neck)**2/12 + (2-.8**2)*dn**2/16,
                           tail**2/12 + dt**2/16, .4*head**2))
    inertia = 1000 * s**5 * (masses * (var + (centres-com[:, None])**2)).sum(1)
    hip, width = hip*s, width*s
    height = hip + .5*width + .6*neck*s
    extent = (L + .8*neck + 2*head + tail)*s
    oral = (neck_x + 2*head - com)*s
    shell_frac = armor * shell * m / (m+b)
    shell_m = .5 * np.min(np.where(active, diam, np.inf), axis=1)*s * (
        shell_frac / (1 + np.sqrt(1-shell_frac)))
    # Distribution of locomotor muscle by actuator volumes. Other tissues fund
    # static proportions as well; regional occupancy does not change tissue totals.
    limb = legs.sum(1)
    axial = .16 * trunk.sum(1) + vt
    share = limb / (limb + axial)
    slender = L / (d*active).max(1)
    swim_eff = (.1+.9*(1-share)) * (.35+.65*slender/(1+slender)) * (
        .50+.50*vt/(vt+.04*trunk.sum(1)))
    land_eff = .10 + .90*share
    front = PI/4 * width**2
    append = (2*leg*dia).sum(1)*s*s
    neck_proj = .6*neck*dn*s*s
    wet_drag = .30*x*x + 500*(.22*front + .85*append + .60*neck_proj)
    dry_drag = .018*x*x*(1+2*armor*shell) + .60*(front+append+neck_proj) + .25*(m+b)/(1+20*hip/x)
    arm = .12*x + hip*.5
    dry_power, wet_power = 36*mu*m*land_eff, 36*mu*m*swim_eff
    # Kinematic stride limit represented by the maximal thrust that drag
    # can balance at the Froude speed; zero-energy coasting still decelerates.
    dry_force = np.minimum.reduce([48*mu*x*x*land_eff, .85*9.81*(m+b),
                                   dry_drag*9.81*(4*hip+.08*width)])
    wet_force = 48*mu*x*x*swim_eff
    line = 1000*jaw*x / (1 + neck*s/(width+.12*x))
    gape = 72*jaw*x*x*mouth
    if old:
        width = .12*np.cbrt(m+b)
        extent = .28*np.cbrt(m+b)
        oral, height = extent*.5, extent*1.6
        dry_drag = .018*np.cbrt(m+b)**2*(1+2*shell)
        dry_force = np.minimum(48*mu*x*x, .85*9.81*(m+b))
        dry_power = 36*mu*m
        wet_drag, wet_power, wet_force = dry_drag, dry_power, dry_force
        line, gape, shell_m = 1000*jaw*x, 72*jaw*x*x, .012*shell*x
        arm = .12*x/(1+2*shell)
        inertia = (m+b)*(.28**2+.12**2)*np.cbrt(m+b)**2/20
    return dict(land=speed(dry_force,dry_power,dry_drag), swim=speed(wet_force,wet_power,wet_drag),
                hip=hip, height=height, top=height+head*s, length=extent, width=width, oral=oral, inertia=inertia,
                defense=65+50000*shell_m, line=line, gape=gape, gut=72*gut*m,
                basal=6*m**.75*(1+eye+.4*gut)+3*b, aperture=.0004*eye*x*x,
                dry_drag=dry_drag, wet_drag=wet_drag, leg_drag=425*append, dry_force=dry_force, wet_force=wet_force,
                dry_power=dry_power, wet_power=wet_power, arm=arm, tail=tail*s,
                yaw_drag=wet_drag*(arm**3+(0 if old else (tail*s)**3/12)),
                volume=s**3*vol+b/1000, mass=m+b)


def oral_rate(p, resistance, share=.75):
    cut = p['gape'] * np.maximum(0, 1 - resistance / np.maximum(p['line'], 1e-100))
    full = np.minimum(cut, p['gut'])
    matched = p['gut'] * share
    return full * matched / np.maximum(matched + full * (1-share), 1e-100)


def medium(p, depth, velocity=0.):
    # Depth above hip gradually floats the trunk over one trunk diameter.
    immersion = np.clip((depth-p['hip'])/p['width'],0,1)
    wet_leg = np.minimum(1,depth/np.maximum(p['hip'],1e-100))
    # A wader already pays for the submerged fraction of its leg frontal area.
    leg_drag = p.get('leg_drag',0)
    drag = (1-immersion)*(p['dry_drag']+wet_leg*leg_drag) + immersion*p['wet_drag']
    power = (1-immersion)*p['dry_power'] + immersion*p['wet_power']
    force = (1-immersion)*p['dry_force'] + immersion*p['wet_force']
    yaw = drag*p['arm']**3 + immersion*p['wet_drag']*p['tail']**3/12
    yaw_linear = immersion*p['wet_drag']*p['tail']**2*abs(velocity)/4
    return drag,force,power,yaw,yaw_linear
