# rexglue v0.10 stand-ins (port stubs)

Headers at the paths rexglue v0.10 had them and v0.11 doesn't, so band3 code
written against them still compiles during the v0.11 port. They declare just
what band3 uses; nothing here draws, reads input or presents. In Milestone A
nothing creates any of these objects (band3's app doesn't make its dialogs,
drivers or drawer yet), so they are compile-time stand-ins only.

| Header | Stands in for | Removed by |
|---|---|---|
| `rex/ui/imgui_dialog.h` | `rex::ui::ImGuiDialog` | Milestone D (dialogs on `rex::ui::DialogBase`) |
| `rex/ui/immediate_drawer.h` | `ImmediateDrawer`, `ImmediateTexture` | Milestone D (`band3::ui::Texture` over `ImTextureData`) |
| `rex/ui/keybinds.h` | key binds | Milestone D |
| `rex/input/input.h`, `device.h`, `input_driver.h` | v0.10 input drivers | Milestone B (band3 input as v0.11 `hid` drivers) |
| `rex/system/interfaces/input.h` | `rex::system::IInputSystem` | Milestone B |

Every file here goes when its milestone lands; `src/port_stubs/README.md`
lists the runtime features that are off meanwhile.
