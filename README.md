# Calico Painter

This is a learning project. 

Calico Painter is a texture painter in 3D, made in Godot 4.7.2 with GDExtension. Forward+ is required.

![Demo](docs/demo.gif)

## Method

The main idea behind the painter is that we can draw on the screen (e.g. as if we were drawing directly on the camera) and then remap the result into the UV space. This is possible provided the scene does not change in the meantime. In other words, as long as the brush and the model, the view and the projection matrix do not change between *drawing* on the screen and *committing* the changes onto the target texture, it should all work as expected.

### Setup

#### The Scene

From the point of view of the painter, the scene can be described by three elements:
- **the mesh**: for simplicity, assume that it is a single-surface triangle mesh with position (vec3), normal (vec3) and uv (vec2). If needed, a model matrix might be supplied. The mesh should also be UV-unwrapped for painting. This means that UV islands should generally, well, be *islands*: i.e. no overlaps, a gap between islands to leave room for some dilation, which should remove any visible seams.
- **the camera**: camera and projection matrices must be known. The view matrix is the inverse of the camera and can thus be calculated. 
- **viewport size**: what is the work area?

For the mapping, the target texture size must be known.

### Pipeline

To describe the pipeline, first we must define what the user interaction will be. The user will click the left mouse button, move the mouse and release the button, and they will expect to see the effects of their actions immediately. For a drawing tablet, the interaction is roughly the same, but clicks will become pen down/pen up events.

From the application point of view, the painting loop is something like this:

```
start painting

until done:
    collect inputs
    push data to GPU buffers
    flush (and update preview)

commit pending changes to the target texture
```

#### Input Collection

This is strictly CPU-only. During the paint action, mouse motion events are collected and then processed into *segments*. Each segment is described by its two end points, and each point contains data like position and pressure. 

At this time, input may be stabilized with the use of a stroke stabilizer. In particular, 
- samples may be averaged within a window to produce smoother lines
- inputs that are not far enough from the current stroke end could be rejected. This is like using a leash/rope. The brush starts moving only when the rope is fully taut. 




#### GPU Flush

In this step, all pending work is enqueued onto the GPU. First GPU buffers are updated. Descriptor sets are recreated as needed.

##### Accumulation Pass

This is a compute pass that *rasterizes* the strokes into a R16_UNORM texture that will be cleared only on commit. This texture is the *stroke overlay texture* and is as large as the viewport. The format is R16_UNORM for its uniform precision in [0.f, 1.f], which matches the stored values.

This step also does a 1-px coverage-based anti-aliasing of the stroke to avoid jagged lines.

The rasterization technique shall depend on brush parameters. For a *normal* brush, this means that, for example, passing over and over a point at a fixed opacity does not saturate the input more than the opacity itself does. In other words, each pixel stores the maximum between its current value and the one calculated here.

Please note that this step accumulates data in screen space and everything is reconstructed from it. Therefore, processed strokes can be discarded as their result is already stored. This also means that multiple flushes before committing can simply process only the delta strokes.

This shows the different behavior of a few brush parameters, along with some brush stabilization:
![Strokes](docs/strokes.gif)

##### Depth Prepass

Since most of the passes will work in UV space, a depth \[pre\]pass is needed to access it from other passes. Depth is stored into the *depth texture*. Its texture format is D32_SFLOAT and it is as large as the viewport. 

This pass uses the graphics pipeline to draw the scene (i.e. the mesh as seen from the point of view of the camera).

For precision and simplicity, reverse-Z is used for depth.

As an easy optimization, depth prepass can be calculated once and kept until at least one of model, camera, projection or viewport size changes.

##### Stamp Pass

This pass converts the screen-space data stored into the stroke overlay texture into UV space via rasterization. The output is stored into the *stamp uv texture*, which shares the format with the stroke overlay texture and the size with the texture we will commit the final image to.

This pass does not use depth testing and disables culling as it converts triangles from 3D space to UV space. Therefore, the tests provided by the graphics pipeline stages cannot be used. 

This step "draws" the mesh and reads the depth texture and the stroke overlay. 

The mesh ensures that only the relevant pixels will be touched (thus masking the stroke overlay), and the geometry (model, view, projection) allows us to reconstruct clip space and the screen UVs. From viewspace positions and normals, backfaces can be detected and discarded. A threshold can be added to the grazing angle detection, discarding high angles.

From the depth texture, pixels that refer to hidden parts of the mesh (in view space) can be discarded as well.

For this project, depth is sampled by taking the farthest (i.e. read: the *smallest* since reverse-Z depth is used) sample collected from *textureGather* and then compared with a small relative bias. This approach works well when there are enough samples, i.e. when the mesh does not occupy only a handful of pixels and is relatively close to the camera instead. While this is a clear limitation, it should not affect normal operations as usually one wants the mesh close when drawing onto it...

Below, the effect of backface and depth testing can be observed:
![Occlusion Test](docs/painting-check-occlusion.gif)

##### Apply Pass

This pass works entirely in UV-space and writes a *work texture*, which shares format and size with the *target texture*, i.e. the one we will commit to.

It is a raster pass (quad over UV-space) for simplicity as it can simply be recompiled for a different framebuffer format provided that the desired format can be used as a color attachment. It could also be rewritten as a compute pass, but it would require knowing all formats in advance and introducing `#define`s in the shader to switch format (i.e. a pipeline permutation). The raster approach was simpler, code-wise, for a prototype.

To mitigate UV seams along the UV island borders, one could dilate the result along those borders. In this pass a *dilation map texture* (R8G8_SINT) is used to read the offset to the nearest island texel that must be read. See [Dilation Map Pass](#fixing-uv-seams-the-dilation-map-pass).


#### Fixing UV Seams: The Dilation Map Pass

This pass is computed only as needed: setting a different mesh or different texture requires rebuilding the dilation map. The dilation map is a R8G8_SINT texture that stores the offset to the nearest texel on a UV island.

Truth be told, this is not a single pass but three.

The first pass rasterizes the UV island mask. In other words, it draws the mesh in UV space, without depth testing and with culling disabled.
This texture is temporary and freed once the dilation map is computed. Its format is R8_UNORM and it is as large as the UV space. 

The dilation map pass itself is a compute pass that is executed twice, one along the rows (storing the result into an R8_SINT texture) and one along the columns, which reads the previous execution. 

For each pixel, the row pass finds the nearest island texel within a certain distance to the pixel, thus requiring 2k + 1 steps in the worst case. If the nearest island is too far, a sentinel value is used instead. 

Afterwards, the column pass uses the previous output to find the nearest island texel: 
- if the tested pixel is in the island, it is ivec2(0, 0)
- otherwise, check the stored row offsets along a column that covers the range [y - k, y + k]. Out-of-bounds rows are skipped. Rows that contain the sentinel value are skipped.

This splits an `NxN` 2D test into 2 `N=2k + 1` tests, per pixel, which improves performance dramatically.  

Below, you can compare the painting result without and with dilation:
<img src="docs/seams.png" width="400"/>
<img src="docs/no-seams.png" width="400"/>

#### Commit

Committing to the target texture is just a texture copy from the work texture (produced by the apply pass) to the target texture.

## Possible Improvements

### Undo/Redo

To handle undo redo, a small object that stores a buffer/stack of undo/redo actions could be added. 

Actions are added to the buffer only at commit time. To save memory, only the dirty tiles are stored. Each action holds a list of tiles, and each tile contains its `Rect2i` region and a texture with its previous content, copied and kept on the GPU, since a readback would not be cheap. Both undo and redo swap the saved content with the current one.

Actions shall be added to the buffer only at commit time. A possible optimization will store only the dirty tiles. Each tile contains the Rect2i region and Texture2D the old gpu data, copied with a texture copy and kept in gpu: a readback would not be cheap. At undo/redo time, the current state is swapped with the saved state. 

Changing the mesh or the active (target) texture invalides the buffer.

Editing after an undo invalidates all the reverted history. 

Undo history could be limited to a small number of actions as it might use a lot of VRAM if the texture is large.


### Layer Compositor

A layer compositor would be a nice addition. It allows users to draw on multiple layers and compositing them together like any 2D painting software: chosing blend mode, layer order, duplication, removal, ... 

The painter itself does not need to know about the compositor: the active (target) texture is only one: the one used by the selected layer. In this case, the compositor would swap the real layer with the work texture, for the preview, while still keeping a reference to the active layer.

The preview material does not change, but the bound texture does. Instead of binding the work texture, we can bind the layer compositor output. Each edit should invalidate the cached output.

As an easy optimization, layers below the active one can be cached. Only the current layer and the ones above (which may depend on it) must be invalidated.

Many layer may increase VRAM usage.

The layer UI may be placed below the target texture view.

### Target Types

The painter implementation can be easily extended to add different texture types. Therefore, it could be used to paint other things: roughness, specular, metallic, normals, ... 

Each one of them could have as many layers as possible. In this case, it might be required to unload the unused textures as they may saturate the available VRAM.

UI-wise, this could translate into a side bar with a few tabs that allows us to switch target type. 

While the 3D viewport preview should still show the final render output, an input action (e.g. ALT) could be used to show the work texture as the albedo instead. 

The texture export should be adapted to handle different texture formats.