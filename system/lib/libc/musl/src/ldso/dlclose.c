#include <dlfcn.h>
#include "dynlink.h"

int dlclose(void *p)
{
	return __dlclose(p);
}
