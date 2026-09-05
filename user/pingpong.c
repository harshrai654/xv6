#include "kernel/types.h"
#include "user/user.h"

int main(int argc, char *argv[])
{
  int p1[2], p2[2];
  pipe(p1);
  pipe(p2);

  int childPid = fork();

  if (childPid == -1)
  {
    fprintf(2, "Unable to fork child!");
  }

  // child
  if (childPid == 0)
  {
    char buff[1];

    int bytesRead = read(p1[0], buff, 1);

    if (bytesRead >= 1)
    {
      int pid = getpid();
      printf("%d: received ping\n", pid);
      fprintf(p2[1], "\n");
    }

    exit(0);
  }
  else
  {
    fprintf(p1[1], "\n");

    char buff[1];

    int bytesRead = read(p2[0], buff, 1);

    if (bytesRead >= 1)
    {
      int pid = getpid();
      printf("%d: received pong\n", pid);
    }

    exit(0);
  }
}
