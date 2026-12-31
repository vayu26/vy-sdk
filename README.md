# The VayuOS SDK

Apps for [VayuOS](docs/guide.md) devices, in C. An app is one `.wasm` file: the same file runs on every device, whatever its
chip, its display's size or its shape, and it can reach nothing on the device that its user did not allow.

```
./vy setup --publisher "Your name"     # the compiler (about 120 MB, once) and the key that signs your apps
./vy new hello                         # an app that works
./vy build hello                       # hello/build/hello.wasm, checked and signed
./vy install hello                     # onto the board on this computer's USB port
```

Start with **[the guide](docs/guide.md)**. Then: [every setting of `vy.json`](docs/project.md) · [signs for the tile](docs/icons.md) ·
[the widget kit](docs/kit.md) · [LVGL](docs/lvgl.md) · [drawing by hand](docs/draw.md) · [vyr by itself](docs/vyr.md) ·
[commands of the device's shell](docs/command.md) · [every call there is](docs/reference.md) ·
[into the store](docs/publish.md) · [what we promise](docs/promise.md).

Python 3.9 or newer is all it needs. Building works on macOS, Linux and Windows; talking to a board on macOS and Linux
(`pip3 install pyserial`). So far it was used on macOS only: tell us what does not work elsewhere.

Licence: [Apache 2.0](LICENSE); what comes from others is in [NOTICE](NOTICE). What you make with it is yours.
