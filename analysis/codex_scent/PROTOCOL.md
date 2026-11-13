# Scent model protocol (before C++ changes)

Parent: e6dd450. Source is the clean feat/scent worktree; observations may come
from the explicitly identified Codex A archives in the main checkout. No C++
has been changed, compiled or run for this task.

Question: does vision plus an exponentially decaying diffusing metabolic odour
produce low-density relief, and can the resulting search support maintenance?

Prediction: vision-only encounter frequency is linear in prey count at low
density. Finite handling time makes it concave at high density, so per-prey
hazard is constant at low density and decreases at high density. A detectable
isolated trail also has a finite capture cross-section and therefore contributes
a linear low-density term. Neither finite visual range nor trail expiry alone
implies a type-III response. Thresholded overlapping odours can produce an
intermediate superlinear contribution, but direct vision remains a linear
floor. Diffusion can also erase usable gradients in a dense uniform field.

Model: dC/dt = D laplacian(C) - ln(2)/tau C + q delta(x-X(t)). Units are scent
units/m², seconds and metres; q is proportional to actual dissipation EU/s.
Use finite-volume no-flux cells (4 m initially), bilinear sampling and central
gradients. Choose D = 6²/(4 tau) initially: 6 m is the radial RMS diffusion
distance over one half-life. The steady infinite-domain point-source solution
is q/(2 pi D) K0(r sqrt(lambda/D)); its singular centre must be cell averaged.
The moving-source wake has characteristic length v/lambda, while v*tau is
the half-decay distance. These are different conventions, not interchangeable.

Search model: a local agent sees within the measured founder cone and range,
otherwise turns up a locally sampled prey-odour gradient above threshold.
Compare matched seeded paths with vision-only and a 64 m omnidirectional
oracle. Keep prey counts 5,10,20,40,80,160,320 fixed after encounters. Label
idealised encounter rates separately from kills; use measured handling and
capture-success sensitivities rather than pretending every encounter is a kill.

Break-even: test f(H)=0.6445 kills/predator-minute. H*=0.6445/a applies only
to a linear response. With handling h minutes use
H*=0.6445/[a(1-0.6445 h)]. If a depends on H, solve f(H)=0.6445 instead.
Compare with predator-free K only if measured and identifiable; a transient
maximum or configured population cap is not an estimate of K.

Outcomes: if no plausible set can meet maintenance below measured K, stop
before C++. If K is unavailable, state that the break-even gate is unresolved
and never report it as passed using a population cap. A model curve is a
prediction, not the required production microcosm measurement. If production
tracking fails or production curves differ only in scale, stop as specified.
