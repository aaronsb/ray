# Ray as a library

All of Ray but its command line lies in a static library, `rbc`. The program `ray` is built on it, and other Qt programs can show Ray inside of their own window.

## Use it

The only header is [rbc/rbc.h](../include/rbc/rbc.h). It needs no Vulkan and names one type of Qt, `QWidget`.

```cpp
rbc::View view;
layout->addWidget(view.widget());
view.onReady = [&] { view.run("exposure 1"); };
view.open("scenes/planet/continents.scene");
```

- `open` shows a scene file, and `show` a scene from text. If that fails, the answer says why, and the scene before stays.
- `run` takes a line as typed at Ray's prompt. [Commands and keys](scene-controls.md#commands-and-keys) lists them all.
- A scene takes some frames to begin, and `goto` takes a moment to arrive. Until then `run` refuses. `ready` and `onReady` tell when it works.
- The keys for walking and brightness work while the view has the focus. Those that open files or other scenes are left to the program around it.

[rbc_window](../tools/rbc_window/main.cpp) is a whole program with it, in 50 lines. It reads command lines from standard input:

```sh
echo "exposure 1" | ./build/rbc_window scenes/planet/forest.scene
```

In CMake, `target_link_libraries(program PRIVATE rbc)` is enough within this source tree.

## What still sticks

- **No installation yet.** The library knows the folders of its scenes and shaders by the paths of this source tree and build. Shaders beside the program come first.
- **Session and editor are one class.** `SceneSession` runs the commands and is also the window of the editor. So the library brings the editor along: `scene_session.cpp`, `workspace.cpp`, `scene_editor.cpp`, `scene_graph.cpp` and `panel_dock.cpp`.
- **Each scene gets a new window and Vulkan device.** So another scene takes seconds, and the picture is gone meanwhile.
- **Ray writes to standard output** while it loads: names of meshes, levels of splats. Answers to commands do not go there.
- **It sets the number format** of the whole process to a decimal point, since scenes and scripts need it.
