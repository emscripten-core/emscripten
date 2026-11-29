/**
 * @license
 * Copyright 2026 The Emscripten Authors
 * SPDX-License-Identifier: MIT
 */

// There is no catch-all event mechanism available in the Audio Worklet scope
// to detect script errors. So include this var as the last statement of the
// script in ASSERTIONS builds. If we get as far as here, we know that the
// Worklet completed executing the whole script.
var audioWorkletScriptEvaluated = true;
