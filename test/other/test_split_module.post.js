#preprocess
#include "save_profile_data.js"

{{{ asyncIf(ASYNCIFY == 2) }}}function saveProfileData() {
  save_profile_data();

#if ASYNCIFY == 2
  // The instrumented build has nothing to load.
  if (!wasmExports['__write_profile']) await _load_deferred(1 + programArgs.length);
#endif
  // Say hello *after* recording the profile so that all functions are deferred.
  var result = _say_hello();
  if (typeof Asyncify !== 'undefined') {
    console.log((result instanceof Promise) ? 'result is promise' : '');
  }
}

addOnPostRun(saveProfileData);
