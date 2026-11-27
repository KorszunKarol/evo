"""Numerical fixtures for the rendering contracts. Requires Python 3 and NumPy."""
import argparse
from math import cosh, exp, expm1, pi, sinh, sqrt
from pathlib import Path

import numpy as np


def smooth(t):
    t = np.clip(t, 0.0, 1.0)
    return t*t*(3.0-2.0*t)


def weather_atlas():
    """Periodic Perlin and inverted Worley F1 at 8 and 16 cells per tile."""
    rng = np.random.default_rng(4481)
    z, x = np.mgrid[:256, :256]
    layers = []
    for n in (8, 16):
        theta = rng.uniform(0, 2*pi, (n, n))
        features = rng.uniform(0.12, 0.88, (n, n, 2))
        px, pz = (x+0.5)*n/256, (z+0.5)*n/256
        ix, iz = px.astype(int), pz.astype(int)
        fx, fz = px-ix, pz-iz
        wx, wz = fx**3*(fx*(6*fx-15)+10), fz**3*(fz*(6*fz-15)+10)
        perlin = np.zeros_like(fx)
        d2 = np.full_like(fx, 4.0)
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                index = (iz+dz) % n, (ix+dx) % n
                site = features[index]
                d2 = np.minimum(d2, (dx+site[..., 0]-fx)**2 + (dz+site[..., 1]-fz)**2)
                if dx >= 0 and dz >= 0:
                    dot = np.cos(theta[index])*(fx-dx) + np.sin(theta[index])*(fz-dz)
                    perlin += (wx if dx else 1-wx)*(wz if dz else 1-wz)*dot
        layers.append(0.55*(0.5+perlin) + 0.45*(1-np.sqrt(d2)))
    broad, detail = layers
    return np.rint(255*np.stack([smooth((broad*0.78+detail*0.22-0.32)/0.36),
                                 smooth((broad*0.61+detail*0.39-0.42)/0.34)], axis=-1)).astype(np.uint8)


def sample_weather(atlas, p):
    c = p*(256/8192)-0.5
    i = np.floor(c).astype(int)
    f = c-i
    m = np.zeros_like(c)
    for dz in (0, 1):
        for dx in (0, 1):
            w = (f[..., 0] if dx else 1-f[..., 0])*(f[..., 1] if dz else 1-f[..., 1])
            m += w[..., None]*atlas[(i[..., 1]+dz) % 256, (i[..., 0]+dx) % 256]
    return m/255


def cloud_tests(atlas):
    rng = np.random.default_rng(155)
    p = rng.uniform(-4096, 4096, (768, 2))
    heights = rng.uniform(0, 280, (len(p), 1))
    v = np.array([0.8, -0.6])
    drift = np.array([361., -83.])
    for mu in (0.85, 0.5, 0.25, 0.12):
        slope = v*sqrt(1-mu*mu)/mu
        def transmission(nodes, weights, origins=p, altitude=heights):
            tau = np.zeros(len(p))
            for u, weight in zip(nodes, weights):
                m = sample_weather(atlas, origins+(900+240*u-altitude)*slope-drift)
                tau += weight*6*u*(1-u)*((1-u)*m[:, 0]+u*m[:, 1])
            return np.exp(-2.4*tau/mu)
        nodes, weights = np.polynomial.legendre.leggauss(3)
        samples = (nodes+1)/2, weights/2
        reference = transmission((np.arange(256)+0.5)/256, np.ones(256)/256)
        approx = transmission(*samples)
        subnodes = np.concatenate([(j+samples[0])/4 for j in range(4)])
        composite = transmission(subnodes, np.tile(samples[1]/4, 4))
        low_error = np.abs(reference-composite)
        assert np.quantile(low_error, .95) < .01
        sky = transmission((np.arange(12)+0.5)/12, np.ones(12)/12)
        # Independently anchor the sky ray at the cloud base, then integrate upward.
        base = p + (900-heights)*slope
        shifted = transmission(*samples, origins=base, altitude=900)
        offset = np.max(np.abs(approx-shifted))
        error = np.abs(reference-approx)
        print(f"cloud mu={mu:.2f}: shadow MAE={error.mean():.6f} p95={np.quantile(error,.95):.6f} "
              f"max={error.max():.6f}, composite12 p95={np.quantile(low_error,.95):.6f}, max={low_error.max():.6f}, sky12 MAE={np.abs(reference-sky).mean():.6f}, same-ray delta={offset:.2e}")
        assert offset < 1e-12 and error.mean() < (0.015 if mu >= 0.5 else 0.09)
    offset = np.array([64., -32.])
    assert np.allclose(sample_weather(atlas, p+offset-(drift+offset)), sample_weather(atlas, p-drift))


def exp_integral(rate, h):
    """Integral of exp(rate*x) from zero to h, including resonance."""
    return expm1(rate*h)/rate if rate else h


def slab(h, rho, trans, k):
    """Diffuse R, T, upwards/downwards beam source per unit incident beam."""
    a, b = (1-trans)*sqrt(3), rho*sqrt(3)
    lam = sqrt(max(0.0, (a-b)*(a+b)))
    norm0 = k*exp_integral(-k, h)
    if abs(a-b) < 1e-14:
        moment = (k*h*h*(0.5-k*h/3+(k*h)**2/8) if k*h < 1e-4
                  else (norm0-k*h*exp(-k*h))/k)
        cs, sn = norm0, moment
        cr, sr = norm0, h*norm0-moment
        den, cap = 1+a*h, b*h
    else:
        pos = k*exp_integral(lam-k, h)
        neg = k*exp_integral(-lam-k, h)
        cs, sn = (pos+neg)/2, (pos-neg)/(2*lam)
        pos, neg = exp(lam*h)*neg, exp(-lam*h)*pos
        cr, sr = (pos+neg)/2, (pos-neg)/(2*lam)
        den = cosh(lam*h)+a*sinh(lam*h)/lam
        cap = b*sinh(lam*h)/lam
    return (cap/den, 1/den, (rho*(cr+a*sr)+trans*b*sr)/den,
            (trans*(cs+a*sn)+rho*b*sn)/den)


def column(layers, sky, beam0, ground, k):
    """Eliminate the lower boundary U_i = albedo_i*D_i + source_i, bottom up."""
    ops = [slab(h, rho, tr, k) for h, rho, tr in layers]
    beams = [beam0]
    for h, _, _ in layers:
        beams.append(beams[-1]*exp(-k*h))
    albedo, source = ground, ground*beams[-1]
    reverse = []
    for i in reversed(range(len(layers))):
        r, t, ju, jd = ops[i]
        denom = 1-r*albedo
        gain = t/denom
        offset = (jd*beams[i]+r*source)/denom
        reverse.append((gain, offset, albedo, source))
        albedo, source = r+t*albedo*gain, ju*beams[i]+t*(albedo*offset+source)
    d, u = [sky], [albedo*sky+source]
    for gain, offset, albedo, source in reversed(reverse):
        d.append(gain*d[-1]+offset)
        u.append(albedo*d[-1]+source)
    return np.array(d), np.array(u), np.array(beams)


def canopy_tests():
    rng = np.random.default_rng(4482)
    worst_budget, worst_split, max_floor, min_flux = 0., 0., 0., 1.
    nodes, weights = np.polynomial.legendre.leggauss(16)
    for case in range(72):
        rho = rng.uniform(0.02, 0.7, 7)
        trans = (1-rho)*(np.ones(7) if case % 6 == 0 else rng.uniform(0.01, 0.75, 7))
        depth = rng.uniform(0, 1.65, 7)
        if case == 0:
            depth.fill(0)
        layers = list(zip(depth, rho, trans))
        k = 1/rng.uniform(0.18, 1)
        sky, beam, ground = rng.random(3)
        d, u, beams = column(layers, sky, beam, ground, k)
        min_flux = min(min_flux, *d, *u)
        absorb = (1-ground)*(beams[-1]+d[-1])
        for j, (h, r, t) in enumerate(layers):
            # Independent volume-absorption integral, not a residual defined as missing flux.
            for node, w in zip(nodes, weights):
                x = h*(node+1)/2
                ra, ta, _, jd = slab(x, r, t, k)
                rb, tb, ju, _ = slab(h-x, r, t, k)
                bx = beams[j]*exp(-k*x)
                down = (ta*d[j]+jd*beams[j]+ra*(tb*u[j+1]+ju*bx))/(1-ra*rb)
                up = rb*down + tb*u[j+1] + ju*bx
                absorb += h*w/2*(1-r-t)*(sqrt(3)*(down+up)+k*bx)
        worst_budget = max(worst_budget, abs(sky+beam-u[0]-absorb))
        new_layers = [(h/2,r,t) for h,r,t in layers for _ in (0,1)]
        fine = column(new_layers, sky, beam, ground, k)
        worst_split = max(worst_split, *(np.abs(f[::2]-v).max() for f,v in zip(fine,(d,u,beams))))
        assert (np.diff(beams) <= 1e-12).all()
        # Black ground transmitted hemispheric flux cannot grow at the bottom of a thicker
        # homogeneous slab. A lit green diffuse source alone may increase with thickness.
        floors = []
        for h in np.linspace(0, 4, 51):
            dd, uu, bb = column([(h, rho[1], trans[1])], sky, beam, 0., k)
            floors.append(dd[-1]+bb[-1])
            assert uu[0]+floors[-1] <= beam+sky+1e-11
        max_floor = max(max_floor, max(np.diff(floors)))
    assert worst_budget < 1e-10 and worst_split < 1e-10 and min_flux >= -1e-12 and max_floor < 1e-11
    print(f"canopy 72 columns: max budget residual={worst_budget:.2e}, split delta={worst_split:.2e}, "
          f"min hemispheric flux={min_flux:.6f}, max positive floor increment={max_floor:.2e}")
    # A perfectly forward-transmitting layer and a perfectly reflecting ground are limiting cases.
    dd, uu, bb = column([(1.2, 0., 1.)], .4, .6, 1., 1.25)
    assert np.allclose(uu, 1.) and np.allclose(dd+bb, 1.)
    # Check the real integer diagnostic against the analytic vertical gap, including empty bands.
    areas = rng.integers(0, 11000, (512, 7))
    photons = np.full(len(areas), 2200)
    for area in areas.T[::-1]:
        photons -= photons*area//(1024+area)
    gap = np.exp(-np.log1p(areas/1024).sum(axis=1))
    err = photons/2200-gap
    assert err.min() >= -1e-15 and err.max() <= 7/2200
    print(f"diagnostic vertical gap: max integer minus continuous={err.max():.6f}, bound={7/2200:.6f}")
    for name, sky, beam in [('sun',0,1), ('sky',1,0)]:
        rgb = [column([(np.log1p(1.),r,t)]*3, sky, beam, g, 1/.8) for r,t,g in
               zip((.08625,.205,.06),(.12875,.20625,.08375),(.105,.062,.034))]
        print(name, "ground diffuse D and U / unit input", [round(x[0][-1],6) for x in rgb],
              [round(x[1][-1],6) for x in rgb])


EDGES = np.array([0, .125, .375, .875, 1.95, 3.85, 6.5, 9.5])


def vertical_tests():
    h = np.array([.02,.11,1.07,.5,.07,.6,1.25])
    def optical_above(y):
        return np.sum(h*(1-smooth((np.asarray(y)[..., None]-EDGES[:-1])/np.diff(EDGES))),axis=-1)
    samples = optical_above(np.linspace(0, EDGES[-1], 8193))
    eps = 1e-6
    z = EDGES[1:-1]
    slopes = (optical_above(z+eps)-2*optical_above(z)+optical_above(z-eps))/eps
    discrepancy = np.abs(-np.diff(optical_above(EDGES))-h).max()
    assert np.max(np.diff(samples)) <= 0 and discrepancy < 1e-12 and np.abs(slopes).max() < 6*eps*np.max(h/np.diff(EDGES)**2)
    print(f"vertical: slab integral error={discrepancy:.2e}, one-sided derivative mismatch "
          f"at 1 µm={np.abs(slopes).max():.2e} m^-1")


RADII = np.array([0., 12., 24., 40., 56.])
KEEP = np.array([1., 1., .45, .13, 0.])
K = 80


def radial_probability(r2):
    j = np.clip(np.searchsorted(RADII[1:]**2, r2), 0, len(KEEP)-2)
    s = (r2-RADII[j]**2)/(RADII[j+1]**2-RADII[j]**2)
    return KEEP[j]+(KEEP[j+1]-KEEP[j])*smooth(s)


def meadow_tests():
    # A fixed toroidal best-candidate tile, 80 roots and one permutation of ranks per m².
    rng = np.random.default_rng(4483)
    sites = []
    for rank in range(K):
        candidates = rng.random((32,2))
        if sites:
            delta = np.abs(candidates[:,None]-np.array(sites))
            dist = np.sum(np.minimum(delta,1-delta)**2,axis=2)
            take = np.argmax(dist.min(axis=1))
        else:
            take = 0
        sites.append(candidates[take])
    sites = np.array(sites)
    # Distinct integer world cells keep their own deterministic translation and rank rotation.
    x, z = np.meshgrid(np.arange(-65,67), np.arange(-65,67))
    cells = np.stack([x.ravel(),z.ravel()], axis=1)
    local = (sites[None,:,:]+rng.random((len(cells),1,2))) % 1
    roots = (local+cells[:,None,:]).reshape(-1,2)
    ranks = ((np.arange(K)+rng.integers(0,K,(len(cells),1)))%K).ravel()
    def weights(camera):
        d = roots-np.asarray(camera)
        return np.clip(K*radial_probability(np.sum(d*d,axis=1))-ranks,0.,1.)
    predicted = K*pi*np.dot(np.diff(RADII**2), (KEEP[:-1]+KEEP[1:])/2)
    totals = np.array([weights(c).sum() for c in [(0,0),(.2,.7),(.999999,.5),(1.000001,.5),(1.54,-.37)]])
    left, right = weights((.999999,.5)), weights((1.000001,.5))
    motion = np.abs(right-left).max()
    s = np.max(1.5*np.abs(np.diff(KEEP))*2*RADII[1:]/np.diff(RADII**2))
    bound = K*s*2e-6
    assert np.max(np.abs(totals/predicted-1))<.002 and motion <= bound+1e-12
    # Exact residency invariant: a newly allocated 8 m tile lies outside support at a snap.
    # Include every intersecting tile by its AABB (guard of one extra tile on both axes).
    c0, c1 = 7.999999, 8.000001
    camera_path = weights((c0,.5)), weights((c1,.5))
    for cx, alpha in zip((c0,c1),camera_path):
        evicted = np.abs(cells[:,0]//8-np.floor(cx/8))>8
        assert np.all(alpha.reshape(-1,K)[evicted]==0)
    off = np.arange(-80,89)
    near_tiles = (off//8 >= np.floor(c0/8)-8) & (off//8 <= np.floor(c0/8)+8)
    far_tiles = (off//8 >= np.floor(c1/8)-8) & (off//8 <= np.floor(c1/8)+8)
    swapped = off[near_tiles != far_tiles]
    min_range = min(np.min(np.abs(swapped-c1)),np.min(np.abs(swapped+1-c1)))
    assert min_range>56
    print(f"meadow expected={predicted:.3f}, effective count range={totals.min():.3f}..{totals.max():.3f}, "
          f"max relative deviation={np.abs(totals/predicted-1).max():.6%}")
    print(f"2 µm shift: max root opacity delta={motion:.3e}, analytic bound={bound:.3e}, "
          f"closest exchanged cell boundary={min_range:.6f} m")


def pipe_and_gap_tests():
    rng = np.random.default_rng(319)
    weights = rng.uniform(0, 1, (1000, 4))
    parent = rng.uniform(.001, .12, 1000)
    exponent = rng.uniform(1.8, 2.4, 1000)
    child = parent[:,None]*(weights/weights.sum(axis=1)[:,None])**(1/exponent[:,None])
    residual = np.abs((child**exponent[:,None]).sum(axis=1)/parent**exponent-1).max()
    ranks = (np.arange(65536)+.5)/65536
    gaps = []
    for mean in np.linspace(0.001, .999, 101):
        width = min(mean,1-mean,.06)
        mask = 1-smooth((ranks-mean+width)/(2*width))
        gaps.append(abs(mask.mean()-mean))
    error = max(gaps)
    assert residual<1e-12 and error<1e-8
    print(f"pipe 1000 joints: max relative residual={residual:.2e}, gap rank mean error={error:.2e}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--write-atlas", action="store_true")
    args = parser.parse_args()
    atlas = weather_atlas()
    if args.write_atlas:
        atlas.tofile(Path(__file__).parent / "probe/weather.rg8")
    canopy_tests()
    vertical_tests()
    meadow_tests()
    cloud_tests(atlas)
    pipe_and_gap_tests()
