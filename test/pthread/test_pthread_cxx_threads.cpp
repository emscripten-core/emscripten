#include <assert.h>
#include <stdio.h>
#include <thread>
#include <unistd.h>

int main() {
  unsigned int num_cores = std::thread::hardware_concurrency();
  assert(num_cores > 0);
  assert(num_cores == static_cast<unsigned int>(sysconf(_SC_NPROCESSORS_ONLN)));

  std::thread t([num_cores]{
    assert(std::thread::hardware_concurrency() == num_cores);
    printf("in thread\n");
  });
  t.join();
  printf("done\n");
  return 0;
}
