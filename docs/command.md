# Commands

An app without a screen, run by its name in the device's text shell (`./vy shell`, or a terminal on the device):

```c
#include "vy/command.h"
int vy_main(int argc, char** argv) {
  sh_printf("hello %s\n", argc > 1 ? argv[1] : "world");
  return 0;
}
```

`"ui": "none", "type": "command"` in `vy.json`. From this computer: `./vy run hello there`; input from a pipe works as anywhere:
`./vy run wordcount < notes.txt`.

`vy_main` returns the status (0: it did what was asked), or `SH_RUNS`: then it goes on in handlers named before the
`#include` (`SH_ON_LINE`, `SH_ON_KEY`, `SH_ON_TIMER` ..) and ends with `sh_exit(status)`. All of them are in the
[reference](reference.md#command).
