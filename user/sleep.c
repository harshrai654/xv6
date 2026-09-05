#include "kernel/types.h"
#include "user/user.h"
#include "kernel/stat.h"

int main(int argc, char *argv[])
{
  if (argc <= 1)
  {
    fprintf(2, "usage: sleep duration(number of ticks)\n");
    exit(1);
  }

  int tick = atoi(argv[1]);
  sleep(tick);

  exit(0);
}
