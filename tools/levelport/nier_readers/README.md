# NieR:Automata readers

What `../nier2gltf.py` uses to read the game's archives. Point `NIER_DATA` (or `--game`) at the game's `data`
folder, the one holding `data003.cpk`; no other path is needed.

- `research/decoders/cpk.py`: CRI CPK archives with CRILAYLA decompression.
- `research/decoders/eff.py`: DAT/DTT containers (`dat_list`) and the `.eff` visual effects.
- `research/decoders/wmb.py`: WMB3 models. Field names follow WoefulWolf/NieR2Blender2NieR.
- `tools/texture.py`: WTA/WTP textures and DDS (BC1, BC3; BC7 needs the `texture2ddecoder` package).

They come from a separate project, so some comments name scripts that are not here.
