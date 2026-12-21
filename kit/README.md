# kit

What every app of ours is built on, so that they all behave alike on the tablet. An app that takes the reader's place
on the screen has to do some of the reader's work itself; this is that work, written once.

| | |
|---|---|
| `AppWindow` | the window to start from. It **sleeps as the reader does**: on the power button, when the cover closes, and after the reader's "sleep after" time without use (5 minutes, 20 or an hour, or never, as set in the reader; 20 if it was never set). It shows the reader's sleep picture, then puts the tablet to sleep the same way the reader does. Its `sleeping` signal comes first: save there. `woke` follows |
| `Keyboard` | an on-screen keyboard laid out like the reader's (which other programs cannot use) |
| `RefreshMode` | how the panel refreshes what lies under it: `UI`, `Animation`, `Pen` |
| `Kit::beforeApp`, `Kit::setUp` | in `main`: no blinking cursor (each blink is a slow refresh that typing waits behind), no 5 ms wait before frames, and a stop from the system ends the app in order, so it can save |
| `Epaper` | the display library's functions, looked up by name (it ships without headers) |

## Using it

In the app's `CMakeLists.txt`, after `qt_standard_project_setup`:

    add_subdirectory(../kit Kit)
    target_link_libraries(myapp PRIVATE kit kitplugin)

In `main.cpp`: `Q_IMPORT_QML_PLUGIN(KitPlugin)`, `Kit::beforeApp()` before the `QGuiApplication`, `Kit::setUp(app)` after
it. In QML: `import Kit` and `AppWindow { onSleeping: save() ... }`. The SDK build mounts only the app's folder, so the
Makefile mounts this one beside it (`-v "$(CURDIR)/../kit":/kit:ro`); see `diagrams/Makefile`.

## Why it is done this way

- The system is told to ignore the power button and the cover (`HandlePowerKey=ignore`, `HandleLidSwitch=ignore`):
  the reader reads them itself and runs `systemctl start suspend.target`. With the reader stopped, nobody did.
- The press that wakes the tablet arrives once it is awake. As in the reader, a press in the first second after waking
  is not a new one. Should the answer that the tablet is awake not come, a press brings the app back within 3 seconds:
  it is never stuck on the sleep picture.
- Marker and fingers are not watched as they move, which would cost the ink time; every 30 seconds the kit only
  looks whether they were used.
- On a computer (not the `epaper` platform) nothing of this runs: it never puts a computer to sleep.

## Tested

In the VM: the power button puts it to sleep, and so does a minute without use (with "sleep after" set to one minute
there). The VM cannot be woken from outside, nor does it have a cover, so waking and the cover are to be tried on the
real tablet.
