# Dense frame migration

Slice A gates were revalidated before this migration; see the current performance gate report.

CreatureFrameTable now owns exact query energy/max-energy, full ecological traits and presence, carnivore classification (tag or diet), and mate-readiness flag/evaluation tick. Existing packed float columns retain their established consumers. The spatial query retains legacy cell and reduction order. Vision creature candidate processing reads these immutable rows; the legacy index path adapts ECS values to the same calculation. Observer and plant reads remain to migrate.

[Initial evidence](../validation/dense_vision_candidates_2026-09-10.json): 20 targeted tests and 20 full checkpoint comparisons with the preserved baseline pass. Three alternating baseline/candidate pairs (default, 1000 creatures, four workers, PM on, evolution frozen, timing-only off, measured ticks 100–149) reduce median vision mean from 5.767 to 4.334 ms and tick p50 from 24.486 to 22.849 ms. The 3.5 ms vision target is not met yet. No new sanitizer claim is made for this candidate.

Next: finish the table-only creature observation path, then migrate the remaining neighborhood consumers. Retain exact complete-state equality and measure each resulting kernel before advancing to feeding interaction changes.

CSR queries now lower-bound the sorted Z cells and stop after the requested band, preserving cell/row order. Candidate competition is accumulated first; bearings are computed only when a candidate can contribute a visible ray or improve the nearest mate signal. Mate distance and entity tie-breaking use unchanged expressions.

[Query-culling evidence](../validation/vision_query_culling_2026-09-10.json): 21 targeted tests and 20/20 complete checkpoint comparisons with the original baseline pass. The same three-pair frozen, PM-on, four-worker off probe measures vision 5.812 → 3.492 ms and tick p50 24.960 → 22.681 ms. This narrowly meets 3.5 ms in this probe; the margin is within machine noise, so it is not a robust final Slice B pass. Product sampled measurements, current sanitizer checks and remaining consumers are outstanding.
