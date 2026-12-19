addToLibrary({
  // Resolves after a timeout, so that the caller really suspends.
  $later: (value) => new Promise((resolve) => setTimeout(() => resolve(value), 1)),

  get_i64__deps: ['$later'],
  get_i64__sig: 'j',
  get_i64__async: 'auto',
  get_i64: (sync) => {
    return later(42n);
  },

  get_ptr__deps: ['$later'],
  get_ptr__sig: 'p',
  get_ptr__async: 'auto',
  get_ptr: (sync) => {
    return later(43);
  },

  get_i32__deps: ['$later'],
  get_i32__sig: 'i',
  get_i32__async: 'auto',
  get_i32: (sync) => {
    return later(44);
  },
});
