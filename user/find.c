#include "user/user.h"

void find(char *path, char *filename)
{
}

int main(int argc, char *argv[])
{
  if (argc < 2)
  {
    printf("Usage: find <path> filename\n");
    exit(1);
  }

  if (argc < 3)
  {
    find(".", argv[1]);
  }
  else
  {
    find(argv[1], argv[2]);
  }

  exit(0);
}
