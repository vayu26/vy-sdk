/* @NAME@ -- a command of the device's shell: it counts the lines, words and bytes it is given.
 *
 *   vy run . < main.c              from this computer
 *   cat notes.txt | @NAME@         on the device, once installed */
#define SH_ON_LINE on_line
#include "vy/command.h"

static uint32_t s_lines, s_words, s_bytes;

int vy_main(int argc, char** argv) {
  if (argc > 1) {
    sh_printf("%s: counts the lines, words and bytes of its input\n", argv[0]);
    return 2;
  }
  return SH_RUNS;                      /* it goes on in on_line */
}

static void on_line(char* line) {
  if (!line) {                         /* the input's end */
    sh_printf("%u lines, %u words, %u bytes\n", (unsigned)s_lines, (unsigned)s_words, (unsigned)s_bytes);
    sh_exit(0);
    return;
  }
  int in = 0;
  for (; *line; line++, s_bytes++) {
    const int space = *line == ' ' || *line == '\t';
    if (!space && !in) s_words++;
    in = !space;
  }
  s_lines++;
  s_bytes++;                           /* the line's end */
}
