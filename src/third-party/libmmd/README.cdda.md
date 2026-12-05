# libmmd in CDDA Modern Mode

PMX reader, animation evaluator, and VMD support from libmmd 0.3.2, commit `8164888558002c0a413029078e534b555319446d`. See [upstream](https://github.com/haturatu/libmmd/tree/8164888558002c0a413029078e534b555319446d), [license](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md).

CDDA passes validated input streams to the reader and applies game-specific allocation limits. The game builds this code as a private C++20 static library.

The animation evaluator accepts optional indexed controls so CDDA can update a pose without rebuilding VMD or VPD bindings each frame.

The Bullet backend uses CDDA's visual clock. Local changes bound the simulation, recognize PMX 2.1 joint types, and build Bullet triangle and rope soft bodies from validated PMX material topology. Source files in this directory retain the libmmd license. The separate Bullet snapshot has its own license.
