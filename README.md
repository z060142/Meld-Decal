# Meld Decal

An entity component for CRYENGINE 5.7.1 LTS that is placed over the seam between models and makes models which intersect look like one piece.
It draws the models inside its box a second time where they are, with the soft depth test of the terrain shader, so that a buried surface shows through the surface of the other model: fully at the intersection line, fading out from there.
The box sets where this happens, Blend Distance how far it reaches, and the rotation only the share each model gets.

This version is built into `CryDefaultEntities`, so the engine has to be changed and built. If you need a pure plugin which leaves the engine as it is, use [Meld Decal plugin](https://github.com/z060142/CRYENGINE-Meld-Decal-plugin). Both register the same component, so use one of them, not both.

## Contents

- `src\`: the finished versions of the 9 files, in the same paths as in the engine.
- `meld-decal-5.7.1.patch`: the same change as a patch against the 5.7.1 source.

Development and testing happen in the engine's own repository. This one only holds the result.

## Install

Apply the patch in the engine root. Keep `-c core.autocrlf=false`, or the line endings are rewritten to CRLF:

```powershell
git -c core.autocrlf=false apply --whitespace=nowarn E:\Coding6\MeldDecal\meld-decal-5.7.1.patch
```

Then generate the build solution again (four source files are new) and rebuild `CryDefaultEntities`. That is the only module to build: the 3D engine and the renderer are not changed, so everything else can stay the official binaries.

## Use

Create Object → Components → Effects → Meld Decal, placed on the seam.

| Control | Effect |
|---|---|
| Position, scale | The box in which it works |
| Rotation | The more parallel a model's surfaces are to the Z axis of the decal, the bigger its share |
| Blend Distance | How far from the intersection line the materials reach onto the other surface, in meters |
| Opacity | Overall strength |
| Diffuse / Normal / Specular | How much of color, normal map and gloss is blended |
| Border | Outer part of the box used to fade out |
| Angle Influence / Sharpness | How much and how sharply the angle sets the shares |

The models have to be brushes with an Illum material, without Blend Layer or Dirt Layer, and without Ignore Terrain Layer Blending. Others are left out, and the console says why.

## Limits

- The terrain takes no part, only models do.
- A change inside a model's material shows only after the level is loaded again.
- Everything is rebuilt whenever a model underneath moves, so it does not suit objects that keep moving.
- Once a model switches to a lower LOD the overlay no longer fits it.
- The width of the transition changes with the view angle, and the dark SSDO line in the crease stays.
- Only tested in Sandbox with DX11.

## Demo

[![Meld Decal demo](https://img.youtube.com/vi/uLiv10fIpzY/0.jpg)](https://www.youtube.com/watch?v=uLiv10fIpzY)

https://www.youtube.com/watch?v=uLiv10fIpzY

## License

Original work © 2026 Sherefox, licensed under MIT.
Modifications to CRYENGINE remain subject to the CRYENGINE Limited License Agreement.
See [LICENSE.md](LICENSE.md) for details.
