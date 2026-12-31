# What we promise

**An app you build today runs on later systems.** Calls are added, never changed or taken away.

| made with | |
|---|---|
| `lvgl`, `draw`, `none` | runs on every later system |
| `kit`, `vyr` | the app and the system share the tree's layout in memory, which has a number (now `VYR4`). A system with another number refuses the app and says that it needs a rebuild; it never misreads it. We change it only for a very good reason, and say so in CHANGELOG.md |

**API level.** The system has one number for what it can do: 1 today. `"api": 2` in `vy.json` will mean that the app needs what
came with 2; a system at 1 then says "needs a newer system" and does not start it.

**What is not there does not hurt.** A device without a microphone answers "none" to every call about microphones. One app
for all devices, that looks before it uses, is the rule, not the exception.
