# Test models (CC0)

The mini-playable level loads three CC0 (public-domain) models. They are **not**
committed to git — fetch them with:

```powershell
pwsh vulkan/assets/fetch_models.ps1
```

| File | Source | License |
|------|--------|---------|
| spot.obj | Keenan Crane's "Spot", via [alecjacobson/common-3d-test-models](https://github.com/alecjacobson/common-3d-test-models) | CC0 |
| suzanne.obj | Blender "Suzanne", same archive | CC0 |
| teapot.obj | Utah teapot, same archive | CC0 |

If a model is missing at runtime the level simply skips it (see `buildLevel()`).
