"""vy -- apps for VayuOS, and its boards, from this computer.

An app's project (docs/guide.md):

  vy setup [--publisher NAME]         the compiler, once; a key to sign your apps with
  vy new DIRECTORY [--ui KIND] ..     a new app: kit (the widget kit), vyr, lvgl, draw, none
  vy build [DIRECTORY]                its .wasm, checked and signed
  vy check [FILE | DIRECTORY]         would a device take it? What it is and what it asks for
  vy publish [DIRECTORY]              hand it in to the store (docs/publish.md)

The store:

  vy store list | search WORDS | show APP
  vy store install [-g] APP ..        onto a board of this computer's: for those without a network of their own (on others: their
                                      Store app, or `store` in their shell)

A board:

  vy devices                          the boards on its USB ports
  vy shell [COMMAND ..]               the board's shell; or one command: its output, its exit status, input from a pipe
  vy logcat [-d] [TAG[:LEVEL] ..]     the log, what is kept of it first (-o: the board prints only those meanwhile)
  vy apps | perm [APP [WHAT on|off]]  the apps there are; what they may do
  vy install [-g] [FILE ..]           an app (.wasm, .blob) into the board's store; -g: allow all it asks for,
                                      and a native app's publisher. No FILE: the project here, built
  vy uninstall APP ..
  vy run [-g] FILE [ARGUMENT ..]      an app from this computer, in the board's memory only (FILE: ".", the project here)
  vy push FILE .. TO                  files, or whole directories, onto the memory card
  vy pull PATH .. [TO]                and from it
  vy ls | rm | mv | cp | mkdir | rmdir | stat | cat | df [..]    the shell's own, on the card
  vy reboot [loader | rom | slot a|b]
  vy wait [SECONDS]                   until its shell answers
  vy name [NAME]                      call the board so from now on (no NAME: forget it)
  vy release                          let go of the port (for vyb), if another vy holds it

  -s BOARD   which one: its name, its USB serial number or the end of that, its port; or VY_BOARD
  -b RATE    a serial port's (remembered once it has worked)
  --json     lists as JSON: devices, apps, ls, df
"""
