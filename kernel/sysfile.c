//
// File-system system calls.
// Mostly argument checking, since we don't trust
// user code, and calls into file.c and fs.c.
//

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "stat.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "fcntl.h"
#include "memlayout.h"

// Fetch the nth word-sized system call argument as a file descriptor
// and return both the descriptor and the corresponding struct file.
static int
argfd(int n, int *pfd, struct file **pf)
{
  int fd;
  struct file *f;

  if (argint(n, &fd) < 0)
    return -1;
  if (fd < 0 || fd >= NOFILE || (f = myproc()->ofile[fd]) == 0)
    return -1;
  if (pfd)
    *pfd = fd;
  if (pf)
    *pf = f;
  return 0;
}

// Allocate a file descriptor for the given file.
// Takes over file reference from caller on success.
static int
fdalloc(struct file *f)
{
  int fd;
  struct proc *p = myproc();

  for (fd = 0; fd < NOFILE; fd++)
  {
    if (p->ofile[fd] == 0)
    {
      p->ofile[fd] = f;
      return fd;
    }
  }
  return -1;
}

uint64
sys_dup(void)
{
  struct file *f;
  int fd;

  if (argfd(0, 0, &f) < 0)
    return -1;
  if ((fd = fdalloc(f)) < 0)
    return -1;
  filedup(f);
  return fd;
}

uint64
sys_read(void)
{
  struct file *f;
  int n;
  uint64 p;

  if (argfd(0, 0, &f) < 0 || argint(2, &n) < 0 || argaddr(1, &p) < 0)
    return -1;
  return fileread(f, p, n);
}

uint64
sys_write(void)
{
  struct file *f;
  int n;
  uint64 p;

  if (argfd(0, 0, &f) < 0 || argint(2, &n) < 0 || argaddr(1, &p) < 0)
    return -1;

  return filewrite(f, p, n);
}

uint64
sys_close(void)
{
  int fd;
  struct file *f;

  if (argfd(0, &fd, &f) < 0)
    return -1;
  myproc()->ofile[fd] = 0;
  fileclose(f);
  return 0;
}

uint64
sys_fstat(void)
{
  struct file *f;
  uint64 st; // user pointer to struct stat

  if (argfd(0, 0, &f) < 0 || argaddr(1, &st) < 0)
    return -1;
  return filestat(f, st);
}

// Create the path new as a link to the same inode as old.
uint64
sys_link(void)
{
  char name[DIRSIZ], new[MAXPATH], old[MAXPATH];
  struct inode *dp, *ip;

  if (argstr(0, old, MAXPATH) < 0 || argstr(1, new, MAXPATH) < 0)
    return -1;

  begin_op();
  if ((ip = namei(old)) == 0)
  {
    end_op();
    return -1;
  }

  ilock(ip);
  if (ip->type == T_DIR)
  {
    iunlockput(ip);
    end_op();
    return -1;
  }

  ip->nlink++;
  iupdate(ip);
  iunlock(ip);

  if ((dp = nameiparent(new, name)) == 0)
    goto bad;
  ilock(dp);
  if (dp->dev != ip->dev || dirlink(dp, name, ip->inum) < 0)
  {
    iunlockput(dp);
    goto bad;
  }
  iunlockput(dp);
  iput(ip);

  end_op();

  return 0;

bad:
  ilock(ip);
  ip->nlink--;
  iupdate(ip);
  iunlockput(ip);
  end_op();
  return -1;
}

// Is the directory dp empty except for "." and ".." ?
static int
isdirempty(struct inode *dp)
{
  int off;
  struct dirent de;

  for (off = 2 * sizeof(de); off < dp->size; off += sizeof(de))
  {
    if (readi(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
      panic("isdirempty: readi");
    if (de.inum != 0)
      return 0;
  }
  return 1;
}

uint64
sys_unlink(void)
{
  struct inode *ip, *dp;
  struct dirent de;
  char name[DIRSIZ], path[MAXPATH];
  uint off;

  if (argstr(0, path, MAXPATH) < 0)
    return -1;

  begin_op();
  if ((dp = nameiparent(path, name)) == 0)
  {
    end_op();
    return -1;
  }

  ilock(dp);

  // Cannot unlink "." or "..".
  if (namecmp(name, ".") == 0 || namecmp(name, "..") == 0)
    goto bad;

  if ((ip = dirlookup(dp, name, &off)) == 0)
    goto bad;
  ilock(ip);

  if (ip->nlink < 1)
    panic("unlink: nlink < 1");
  if (ip->type == T_DIR && !isdirempty(ip))
  {
    iunlockput(ip);
    goto bad;
  }

  memset(&de, 0, sizeof(de));
  if (writei(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
    panic("unlink: writei");
  if (ip->type == T_DIR)
  {
    dp->nlink--;
    iupdate(dp);
  }
  iunlockput(dp);

  ip->nlink--;
  iupdate(ip);
  iunlockput(ip);

  end_op();

  return 0;

bad:
  iunlockput(dp);
  end_op();
  return -1;
}

static struct inode *
create(char *path, short type, short major, short minor)
{
  struct inode *ip, *dp;
  char name[DIRSIZ];

  if ((dp = nameiparent(path, name)) == 0)
    return 0;

  ilock(dp);

  if ((ip = dirlookup(dp, name, 0)) != 0)
  {
    iunlockput(dp);
    ilock(ip);
    if (type == T_FILE && (ip->type == T_FILE || ip->type == T_DEVICE))
      return ip;
    iunlockput(ip);
    return 0;
  }

  if ((ip = ialloc(dp->dev, type)) == 0)
    panic("create: ialloc");

  ilock(ip);
  ip->major = major;
  ip->minor = minor;
  ip->nlink = 1;
  iupdate(ip);

  if (type == T_DIR)
  {              // Create . and .. entries.
    dp->nlink++; // for ".."
    iupdate(dp);
    // No ip->nlink++ for ".": avoid cyclic ref count.
    if (dirlink(ip, ".", ip->inum) < 0 || dirlink(ip, "..", dp->inum) < 0)
      panic("create dots");
  }

  if (dirlink(dp, name, ip->inum) < 0)
    panic("create: dirlink");

  iunlockput(dp);

  return ip;
}

uint64
sys_open(void)
{
  char path[MAXPATH];
  int fd, omode;
  struct file *f;
  struct inode *ip;
  int n;

  if ((n = argstr(0, path, MAXPATH)) < 0 || argint(1, &omode) < 0)
    return -1;

  begin_op();

  if (omode & O_CREATE)
  {
    ip = create(path, T_FILE, 0, 0);
    if (ip == 0)
    {
      end_op();
      return -1;
    }
  }
  else
  {
    if ((ip = namei(path)) == 0)
    {
      end_op();
      return -1;
    }
    ilock(ip);
    if (ip->type == T_DIR && omode != O_RDONLY)
    {
      iunlockput(ip);
      end_op();
      return -1;
    }
  }

  if (ip->type == T_DEVICE && (ip->major < 0 || ip->major >= NDEV))
  {
    iunlockput(ip);
    end_op();
    return -1;
  }

  if ((f = filealloc()) == 0 || (fd = fdalloc(f)) < 0)
  {
    if (f)
      fileclose(f);
    iunlockput(ip);
    end_op();
    return -1;
  }

  if (ip->type == T_DEVICE)
  {
    f->type = FD_DEVICE;
    f->major = ip->major;
  }
  else
  {
    f->type = FD_INODE;
    f->off = 0;
  }
  f->ip = ip;
  f->readable = !(omode & O_WRONLY);
  f->writable = (omode & O_WRONLY) || (omode & O_RDWR);

  if ((omode & O_TRUNC) && ip->type == T_FILE)
  {
    itrunc(ip);
  }

  iunlock(ip);
  end_op();

  return fd;
}

uint64
sys_mkdir(void)
{
  char path[MAXPATH];
  struct inode *ip;

  begin_op();
  if (argstr(0, path, MAXPATH) < 0 || (ip = create(path, T_DIR, 0, 0)) == 0)
  {
    end_op();
    return -1;
  }
  iunlockput(ip);
  end_op();
  return 0;
}

uint64
sys_mknod(void)
{
  struct inode *ip;
  char path[MAXPATH];
  int major, minor;

  begin_op();
  if ((argstr(0, path, MAXPATH)) < 0 ||
      argint(1, &major) < 0 ||
      argint(2, &minor) < 0 ||
      (ip = create(path, T_DEVICE, major, minor)) == 0)
  {
    end_op();
    return -1;
  }
  iunlockput(ip);
  end_op();
  return 0;
}

uint64
sys_chdir(void)
{
  char path[MAXPATH];
  struct inode *ip;
  struct proc *p = myproc();

  begin_op();
  if (argstr(0, path, MAXPATH) < 0 || (ip = namei(path)) == 0)
  {
    end_op();
    return -1;
  }
  ilock(ip);
  if (ip->type != T_DIR)
  {
    iunlockput(ip);
    end_op();
    return -1;
  }
  iunlock(ip);
  iput(p->cwd);
  end_op();
  p->cwd = ip;
  return 0;
}

uint64
sys_exec(void)
{
  char path[MAXPATH], *argv[MAXARG];
  int i;
  uint64 uargv, uarg;

  if (argstr(0, path, MAXPATH) < 0 || argaddr(1, &uargv) < 0)
  {
    return -1;
  }
  memset(argv, 0, sizeof(argv));
  for (i = 0;; i++)
  {
    if (i >= NELEM(argv))
    {
      goto bad;
    }
    if (fetchaddr(uargv + sizeof(uint64) * i, (uint64 *)&uarg) < 0)
    {
      goto bad;
    }
    if (uarg == 0)
    {
      argv[i] = 0;
      break;
    }
    argv[i] = kalloc();
    if (argv[i] == 0)
      goto bad;
    if (fetchstr(uarg, argv[i], PGSIZE) < 0)
      goto bad;
  }

  int ret = exec(path, argv);

  for (i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);

  return ret;

bad:
  for (i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);
  return -1;
}

uint64
sys_pipe(void)
{
  uint64 fdarray; // user pointer to array of two integers
  struct file *rf, *wf;
  int fd0, fd1;
  struct proc *p = myproc();

  if (argaddr(0, &fdarray) < 0)
    return -1;
  if (pipealloc(&rf, &wf) < 0)
    return -1;
  fd0 = -1;
  if ((fd0 = fdalloc(rf)) < 0 || (fd1 = fdalloc(wf)) < 0)
  {
    if (fd0 >= 0)
      p->ofile[fd0] = 0;
    fileclose(rf);
    fileclose(wf);
    return -1;
  }
  if (copyout(p->pagetable, fdarray, (char *)&fd0, sizeof(fd0)) < 0 ||
      copyout(p->pagetable, fdarray + sizeof(fd0), (char *)&fd1, sizeof(fd1)) < 0)
  {
    p->ofile[fd0] = 0;
    p->ofile[fd1] = 0;
    fileclose(rf);
    fileclose(wf);
    return -1;
  }
  return 0;
}

uint64 sys_mmap(void)
{
  // For now assuming addr will always be zero
  // So mmap will deecide the virtaul address range on which to map
  // the file for the calling process
  uint64 addr;

  // number of bytes to map; it might not be the same as the file's length
  int length;

  //  indicates whether the memory should be mapped readable, writeable, and/or executable;
  // we can assume that prot is PROT_READ or PROT_WRITE or both.
  int prot;

  // will be either MAP_SHARED, meaning that modifications to the mapped memory should be written back to the file,
  // or MAP_PRIVATE, meaning that they should not.
  int flags;

  // open file descriptor of the file to map
  int fd;
  struct file *f;

  // starting point in the file at which to map
  // assuming it to be zero for now
  int offset;

  if (argaddr(0, &addr) < 0)
    return -1;

  if (argint(1, &length) < 0)
    return -1;

  if (argint(2, &prot) < 0)
    return -1;

  if (argint(3, &flags) < 0)
    return -1;

  if (argfd(4, &fd, &f) < 0)
    return -1;

  if (argint(5, &offset) < 0)
    return -1;

  if (length <= 0 || offset < 0)
  {
    return -1;
  }

  // We need to validate that if flag is MAP_SHARED then we have fd opened with
  // write permission in order to write back dirty pages back to file.
  if ((flags & MAP_SHARED) && (prot & PROT_WRITE) && !f->writable)
  {
    return -1;
  }

  struct proc *p = myproc();
  uint64 start = TRAPFRAME - PGROUNDUP(length);
  uint64 pgs = PGROUNDUP(length);
  struct vma *v = 0;

  for (int i = 0; i < NVMA; i++)
  {
    if (p->vmas[i].start == 0 && p->vmas[i].size == 0)
    {
      v = &p->vmas[i];
      break;
    }
  }

  // no free vma struct for this process
  if (v == 0)
  {
    return -1;
  }

  for (int i = 0; i < NVMA; i++)
  {
    uint64 temp = start;
    for (int j = 0; j < NVMA; j++)
    {
      if (p->vmas[j].start == 0 && p->vmas[j].size == 0)
      {
        continue;
      }

      uint64 s1 = p->vmas[j].start;
      uint64 e1 = s1 + p->vmas[j].size;
      if (!((start > s1 && start >= e1) || (start < s1 && start + pgs <= s1)))
      {
        start = s1 - pgs;
        break;
      }
    }
    if (temp == start)
    {
      break;
    }
  }

  if (start < PGROUNDUP(p->sz) || start + pgs > TRAPFRAME)
  {
    return -1;
  }

  v->f = f;
  v->flags = flags;
  v->offset = offset;
  v->prot = prot;
  v->size = length;
  v->start = start;

  filedup(f);
  return start;
}

// Unmap [addr, addr+length) for process p.
// Used by both munmap() and exit(). Returns 0 on success, -1 on failure.
int vmunmap(struct proc *p, uint64 addr, int length)
{
  if (length <= 0)
    return -1;

  uint64 start = PGROUNDDOWN(addr);
  uint64 end = PGROUNDUP(addr + length);
  uint64 len = end - start;
  struct vma *v = 0;

  for (int i = 0; i < NVMA; i++)
  {
    if (p->vmas[i].size > 0 &&
        start >= p->vmas[i].start &&
        end <= p->vmas[i].start + PGROUNDUP(p->vmas[i].size))
    {
      v = &p->vmas[i];
      break;
    }
  }

  if (v == 0)
    return -1;

  struct inode *ip = v->f->ip;
  int offset = v->offset + (start - v->start);
  int writeback = (v->flags & MAP_SHARED) && (v->prot & PROT_WRITE);
  // Same chunk size filewrite() uses, so one transaction stays within MAXOPBLOCKS.
  int max = ((MAXOPBLOCKS - 1 - 1 - 2) / 2) * BSIZE;

  for (uint64 pg = start; pg < end; pg += PGSIZE)
  {
    pte_t *pte = walk(p->pagetable, pg, 0);
    int sz = PGSIZE;

    // Lazy mappings may not have a PTE yet.
    if (pte != 0 && (*pte & PTE_V))
    {
      uint64 pa = PTE2PA(*pte);
      if (writeback && offset <= ip->size)
      {
        if (offset + sz > ip->size)
          sz = ip->size - offset;

        int nwritten = 0;
        while (nwritten < sz)
        {
          int n1 = sz - nwritten;
          if (n1 > max)
            n1 = max;

          begin_op();
          ilock(ip);
          if (writei(ip, 0, pa + nwritten, offset + nwritten, n1) < n1)
          {
            iunlock(ip);
            end_op();
            return -1;
          }
          iunlock(ip);
          end_op();
          nwritten += n1;
        }
      }

      kfree((void *)pa);
      *pte = 0;
    }
    offset = offset + PGSIZE;
  }

  if (start == v->start && end == v->start + PGROUNDUP(v->size))
  {
    fileclose(v->f);
    v->f = 0;
    v->start = 0;
    v->size = 0;
    v->offset = 0;
  }
  else if (start == v->start)
  {
    v->start = end;
    v->offset += len;
    v->size -= len;
  }
  else
  {
    v->size -= len;
  }

  return 0;
}

// should remove mmap mappings in the indicated address range.
// If the process has modified the memory and has it mapped MAP_SHARED, the modifications should first be written to the file.
uint64 sys_munmap(void)
{
  uint64 addr;
  int length;

  if (argaddr(0, &addr) < 0)
    return -1;

  if (argint(1, &length) < 0)
    return -1;

  return vmunmap(myproc(), addr, length);
}
