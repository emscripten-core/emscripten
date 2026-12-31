#include <assert.h>
#include <emscripten.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main() {
#ifdef NODEFS
  EM_ASM(
    FS.mkdir('/working');
    FS.mount(NODEFS, { root: '.' }, '/working');
  );
  const char* path = "/working/test_chunked_io.bin";
#else
  const char* path = "test_chunked_io.bin";
#endif

  // Lower MAX_IO_CHUNK so we can exercise multi-chunk read/write/pread/pwrite
  // without allocating >2 GiB, and inject an unmapped Node error code for a
  // sentinel length to verify it maps to EIO rather than errno 0.
  EM_ASM({
    NODEFS.MAX_IO_CHUNK = 16;
    globalThis._writeCalls = 0;
    globalThis._readCalls = 0;
    var origWrite = fs.writeSync;
    var origRead = fs.readSync;
    fs.writeSync = function(fd, buf, off, len, pos) {
      if (len === 13) {
        var e = new RangeError('The value of "length" is out of range');
        e.code = 'ERR_OUT_OF_RANGE';
        throw e;
      }
      globalThis._writeCalls++;
      return origWrite.apply(this, arguments);
    };
    fs.readSync = function(fd, buf, off, len, pos) {
      if (len === 13) {
        var e = new RangeError('The value of "length" is out of range');
        e.code = 'ERR_OUT_OF_RANGE';
        throw e;
      }
      globalThis._readCalls++;
      return origRead.apply(this, arguments);
    };
  });

  int fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
  assert(fd >= 0);

  // 1. Multi-chunk write and read.
  unsigned char wbuf[60];
  for (int i = 0; i < 60; i++) {
    wbuf[i] = (unsigned char)(i * 3 + 7);
  }
  ssize_t n = write(fd, wbuf, sizeof(wbuf));
  assert(n == (ssize_t)sizeof(wbuf));
  assert(EM_ASM_INT({ return globalThis._writeCalls; }) == 4);

  assert(lseek(fd, 0, SEEK_SET) == 0);
  unsigned char rbuf[80];
  memset(rbuf, 0, sizeof(rbuf));
  // Request more than file size to verify short-read termination across chunks.
  n = read(fd, rbuf, sizeof(rbuf));
  assert(n == (ssize_t)sizeof(wbuf));
  assert(memcmp(rbuf, wbuf, sizeof(wbuf)) == 0);
  assert(EM_ASM_INT({ return globalThis._readCalls; }) == 4);

  // 2. Multi-chunk pwrite and pread at a non-zero offset.
  unsigned char pwbuf[40];
  for (int i = 0; i < 40; i++) {
    pwbuf[i] = (unsigned char)(200 - i);
  }
  n = pwrite(fd, pwbuf, sizeof(pwbuf), 10);
  assert(n == (ssize_t)sizeof(pwbuf));

  unsigned char prbuf[40];
  memset(prbuf, 0, sizeof(prbuf));
  n = pread(fd, prbuf, sizeof(prbuf), 10);
  assert(n == (ssize_t)sizeof(prbuf));
  assert(memcmp(prbuf, pwbuf, sizeof(pwbuf)) == 0);

  // 3. Unmapped Node error code must fail with EIO (not return 0 / errno 0).
  errno = 0;
  n = write(fd, wbuf, 13);
  assert(n == -1);
  assert(errno == EIO);

  errno = 0;
  n = pread(fd, prbuf, 13, 0);
  assert(n == -1);
  assert(errno == EIO);

  close(fd);
  printf("done\n");
  return 0;
}
