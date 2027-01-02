# Where did the boat go?

This Qt 6 window draws six triangles against a sunset. It starts with a
deliberate bug. The sky renders and `glGetError()` returns `GL_NO_ERROR`,
but the boat is missing.

Following the video? Open this folder in Lightpad or use
[lesson 11 in the Qt OpenGL course](https://github.com/djeada/OpenGL/tree/main/projects/11_debugging).
The course version includes a standalone rendering test, three captured
frames and a command-line GDB walkthrough. Both versions use the same
breakpoint on [line 29](main.cpp#L29). The target here is `PaperBoat`.
In the course, select `opengl_11`.

Use a C++17 compiler, CMake, Qt 6 Gui and OpenGL development files, and a
desktop OpenGL 3.3 context. The walkthrough was tested on Linux with GDB
15.1 and its Debug Adapter Protocol support.

## Find the missing draw

1. Open this folder in Lightpad, open [main.cpp](main.cpp) and choose
   **Current File**. Click the gutter beside `if (offsetX != boatX)`,
   marked `// Break here`. Press `F5`.
2. In **Variables**, find `glError` and `offsetX`. The draw completed with
   error code 0. Open the **OpenGL** tab in the Debug panel. Check that the
   inputs are `vertices`, `indices`, `mvp` and `pixels`, then click **Read draw**.
3. The orange outline is the missing boat. Click the sail tip (vertex 5),
   choose **Matrix** and select the first row. The transform translates
   `(0, 0.63, 0, 1)` to `(2, 0.63, 0, 1)`. The right edge is at x = w.
   All six triangles are beyond it. The ruler measures the gap from the
   right edge to the tip, 256 pixels in this 512-pixel-wide frame.

![The original draw and the transformed sail tip](../../docs/images/opengl-clipping.png)

## Test the fix without rebuilding

1. Click **Pin**. Keep **Live** enabled. In **Variables**, select the local
   `offsetX`, press `F2`, enter `0.75` and press Enter.
2. Return to **OpenGL** and press `F5` to continue. The sample copies the
   edited value into `boatX` and requests another repaint. The next stop
   captures a new matrix and pixels. Two triangles are inside the viewport
   and four cross the right edge.
3. Keep the first draw pinned. Change `offsetX` to `0` the same way, return
   to **OpenGL** and press `F5`. All six triangles now fit.
4. Choose **Motion** to trace vertex 5 from the pinned draw. Switch to
   **Split** and drag the divider, then choose **Difference** to isolate the
   pixels that changed. Press `F5` again to present the frame in the Qt window.
   `Space` requests another draw and `Esc` closes the window.

![The pinned outline and the corrected draw](../../docs/images/opengl-motion.png)

## Check the result

Compare each draw with the original pinned image. These counts come from
the 512 × 288 framebuffer in the recording. Drivers can round a few pixels
differently along triangle edges.

| Local `offsetX` | Triangle coverage | Changed pixels |
| --- | --- | ---: |
| `2.0` | All six outside | 0 |
| `0.75` | Two inside, four partly clipped | 21,037 |
| `0.0` | All six inside | 24,986 |

The edit lasts for this run. For a permanent fix, change the initializer to
`float boatX = 0.0f;` in `main.cpp`. If you want to inspect the displayed
window first, run with `Ctrl+F5`. The breakpoint above stops before the
window presents the image.

The example reads its 512 × 288 framebuffer into a byte array so the
debugger can compare the actual image with the projected positions.
[The OpenGL inspector guide](../../docs/USER_MANUAL.md#inspecting-an-opengl-draw)
explains how to use your own arrays, matrices and pixel formats.

## Build separately

From this directory on Linux, run

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
./build/PaperBoat
```
