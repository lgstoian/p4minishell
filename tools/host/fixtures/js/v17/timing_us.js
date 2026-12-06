// SPDX-FileCopyrightText: 2026 Stoian Alexandru
// SPDX-License-Identifier: MIT
// Project-authored offline fixture: microsecond monotonicity + bounded frame
// driver. performance.now() reads the ONE clock through app_now_us(); frame(cb)
// reuses the ONE bounded timer queue; timers.run() semantics stay unchanged.
var t0 = performance.now();
var t1 = performance.now();
var monotonic = t1 >= t0;
var fractional = (t1 - Math.floor(t1)) > 0;
var id = frame(function () { console.log("frame"); });
var pending = timers.pending();
console.log("performance.now() monotonic=" + monotonic + " us_resolution=" + fractional);
console.log("frame id=" + id + " queued=" + (id > 0) + " pending=" + pending);
