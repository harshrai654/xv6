#include "kernel/types.h"
#include "user/user.h"

void filter(int);

int main(int argc, char *argv[])
{
  int p[2];
  pipe(p);

  int pid = fork();

  if (pid == -1)
  {
    fprintf(2, "Unable to fork child!");
    exit(1);
  }

  if (pid != 0)
  {
    close(p[0]);
    for (int i = 2; i <= 35; i++)
    {
      write(p[1], &i, sizeof(int));
    }
    close(p[1]);
    int status;
    wait(&status);
    exit(0);
  }
  else
  {
    close(p[1]);
    filter(p[0]);
    exit(0);
  }
}

void filter(int pipeLeftEnd)
{
  int prime;
  int s = read(pipeLeftEnd, &prime, sizeof(int));

  if (s == 0)
  {
    close(pipeLeftEnd);
    return;
  }

  printf("prime %d\n", prime);

  int pp[2];
  pipe(pp);

  int pid = fork();

  if (pid == -1)
  {
    fprintf(2, "Unable to fork child!");
    exit(1);
  }

  if (pid != 0)
  {
    close(pp[0]);
    int j;
    while (read(pipeLeftEnd, &j, sizeof(int)) == sizeof(int))
    {
      if (j % prime != 0)
      {
        write(pp[1], &j, sizeof(int));
      }
    }
    close(pipeLeftEnd);
    close(pp[1]);
    int status;
    wait(&status);
  }
  else
  {
    close(pipeLeftEnd);
    close(pp[1]);
    filter(pp[0]);
  }
}
