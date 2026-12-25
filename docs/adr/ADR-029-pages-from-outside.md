# ADR-029: Pages from outside, with clouds as the first

> Working draft. On `feat/standpoint-navigator` other C++ code can add a panel, questions name what is chosen, and late answers are dropped. Omar's first three pages exist as files. A sketch in Python shows them in both modes and refuses broken ones. The rest is a plan.

Status: Draft
Date: 2026-12-25
Deciders: @aaron
Related: [ADR-028](ADR-028-a-view-of-the-system.md) (the view of the system)
Reversibility: easy until others have files in this form

## Context

The operator wants Ray to be a framework that others use, for its window as well as for its pictures. That is shown when somebody outside Ray's code brings a page with a table, axes, a drawing, a picture and a word for the prompt, in light and dark, without changing Ray.

**The first is Omar, with the page "What makes this cloud look solid?"** One selects model 29, compares its shapes tuft and wing in profile, sees how much of the optical mass lies in puffs up to which width, sees the light from sky and ground beside a matching still from Ray, and then flies to that very cloud.

## Proposed decision

### One form, three ways

A page is plain data, the same types that the navigator uses. It comes from a **file**, from a **program** that Ray asks, or from **C++** built with Ray. The file is enough for the first version: JSON with a format, a version, an id and a short name such as `clouds 29`, which Omar's Python writes beside the measurements. Nothing of Python runs in Ray. A program comes later, with the first question that only a place and a time can answer, such as "which of these clouds is above me now?"

- **Blocks say what is meant:** a pair of pictures, lines over axes, a table, notes, navigation. Numbers stay numbers, with unit, scale and source, and each mode writes them in its own way.
- **One block, `drawing`, says what is drawn,** for figures such as an orbit that no axis holds. It is a plane with its own unit and one scale for both directions, so a circle stays a circle and the rule stays true. Marks and hairlines have the size of the display, so the moon of a small orbit is no harder to hit.
- **Subjects are named once,** and pictures, lines, marks and rows refer to them by a short key. A click on any of them selects the same thing. Where one is (`here`) and what is selected are two fields.
- **Colors are roles.** A label hangs on an anchor and has a priority, and Ray finds its place.
- **A missing value is `null`** and shown as not stated. In a line it leaves a gap, with a small dot on the readings beside it. A number that counts has no unit.
- **A broken block is left out,** also one of a kind that Ray does not know. One line says why, and the rest of the page shows. An unknown role gets the plain color, and unknown fields are left alone.
- **The version is one whole number,** 2 in this trial. A reader refuses any version that it does not know.
- **All pages are collected at the start,** and the list is closed before a window refers to it. A second page with the same id is refused. A short name that two pages want belongs to neither.

### What one looks at, and where one can go

- **A selection has a name of its own:** page, revision and key. The revision is a checksum that Ray takes over the file. An address is not enough. Tuft and wing are both model 29, at one place.
- **A place to fly to is another thing:** a state of the scene, a placed cloud, a time and a camera.
- **A click on a mark, a click on a row, and `in clouds 29 tuft` are one action.** Its target is renewed with every answer, also when the drawing stays the same.
- **An answer belongs to its question.** One that comes after another choice, or after `out`, is dropped. `out` brings back the selection, the layers, the zoom and the focus.

### What a page from elsewhere may do

Its file, and later the answer of a program, is somebody else's text. It shows things and runs nothing.

- **A person names the file or its folder.** Ray does not look for pages where it was started. None can take an id or a word of Ray's own.
- **Each action carries who asked,** a page or a person, and one single place checks it before it runs. This check is not built yet. From a page it lets through `scene`, `goto`, `viewpoint`, `in`, `out`, `chart`, `page` and `clock`, and refuses the rest with a message. `in` with a program works only for a person at the prompt. A mark shows its word before one clicks.
- **`scene` from a page is an id in the list of Ray's own scenes.** It never goes through the function that also searches the folder where Ray was started.
- **Opening a scene and going to a place in it is one step,** which happens whole or not at all. If the scene is refused, the camera stays. Without a scene, the page says why one cannot fly.
- **Text is plain** in every title and label, and never read as HTML, which could load a picture from anywhere. Control characters become a visible sign, also in messages to the terminal.
- **Pictures are PNG or JPEG by their content.** They lie below the page's own folder, also after links are followed. Ray reads each once, and draws the same bytes that it checked. The checksum stands in the same file as the path, so it finds a mix-up and no bad intention.
- **Everything has a limit when the file is read:** 1 MB for the page, 32 blocks, 200 rows, 10,000 points, 2,000 characters in a text, 8 MB and 4,096 pixels a side for a picture, 100 views for the reach of a drawing, 9 ticks on an axis. Numbers are finite. The page as a whole has limits too, for its depth, its letters, the pixels of its pictures and the length of its lines. All of these are proposals.
- **Scenes that a page brings along come later.** They need a visible yes from a person, with the scenes listed. The yes belongs to a checksum over the page and all that its scenes include, and Ray asks again when that changes.

### Who brings what

| Ray | Omar |
| --- | --- |
| Axes, colors, places of labels, what lies under the pointer, rows | Distributions and percentiles with units and weights |
| The flight, and the still from Ray | Matching captures with their camera, sun and origin |
| Both painters | The comparison of two pictures |

## Tests that can fail

1. A page from a file, made outside of Ray, shows a table, axes, a drawing, a picture and a word, in both modes.
2. Tuft and wing stand at one place with one camera. One opens tuft and chooses wing while it loads, and tuft finishes last. Only wing gives the chart, the still and the target of the flight, in both modes. **Passes in the dock for title and rows.** Still, flight and modes have no code yet.
3. Many choices in a row keep no more than two threads busy, and the last one shows. **Passes in the dock.**
4. From a page, `quit`, `save-as` and `in` with a program are refused. `scene` with the name of a file where Ray was started opens Ray's scene or nothing. A scene that is refused leaves the camera where it is. *No code yet.*
5. Broken pages, one for each rule and limit, such as an axis from 5 to 5, a million rows, a link that leads out, an SVG named as PNG, or a file that changes after it was read. Each gets one line within two seconds, and a broken block leaves the rest of the page. **Passes in the sketch,** and for HTML, a long axis and a taken id in the dock.
6. A click on a dot selects its own line, also where the boxes around two lines overlap. Next come the pieces of a line that show, and empty space selects nothing. **Passes in the sketch.**
7. A missing value cuts a line, and nothing is drawn or hit in the gap. Zero is a value, and a line without any is named as not stated. **Passes in the sketch.**
8. Labels are off in a narrow dock, the mode changes, and one selects the moon in the table. Its mark lights up, and "here" stays on the planet. **Passes in the sketch.**

## Open questions

- **Which word leads to that very cloud?** `goto` knows a place, but neither a time nor the key of a cloud.
- **When does the form count as fixed?** My proposal: after Omar's page and one more use it.
- Does Ray need to tell library shapes from placed clouds?
