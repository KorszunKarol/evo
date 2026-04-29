# Simulation Commands

`SimCommand` is the product interaction contract. Engine code submits commands; the simulation applies them at deterministic tick boundaries.

## Rules

- Commands are queued.
- Commands apply before the next fixed simulation tick.
- Commands reference entities by stable product ID.
- Commands never mutate renderer state.
- Commands may be logged for replay.
- Commands can be disabled for science/validation mode.

## Current Status

Implemented:

- spawn plant,
- kill entity,
- add/remove entity energy,
- set time scale value,
- select entity,
- tag entity.

Reserved for later deterministic materializers:

- spawn creature,
- modify terrain,
- modify soil,
- set climate modifier.
