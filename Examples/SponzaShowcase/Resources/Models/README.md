# Sponza model (not included)

The Sponza atrium is **not** committed to this repository. Its license is the
CRYENGINE Limited License Agreement (Crytek), which does not allow
redistribution inside this project.

## Obtain it

Download the glTF copy from the Khronos sample assets, directory
`Models/Sponza/glTF/` (the `.gltf` plus its textures):

<https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/Sponza/glTF>

Check the license files in that directory before using the model.

## Place it

Copy the directory so that the file exists at:

```
Examples/SponzaShowcase/Resources/Models/Sponza/Sponza.gltf
```

The build copies this folder to `build/Examples/SponzaShowcase/Resources/`.
`Sponza/` is git-ignored, so the model will not be committed by accident.

If the file is missing, the example exits with a message pointing here.
