var h = self.Module, l = !!globalThis.WorkerGlobalScope, m = globalThis.name == "em-ww", n, p, u, t, x, w, v, X, C, Y, A, Z, F;

m && (onmessage = a => {
    onmessage = null;
    n = a = a.data;
    p = a.B;
    q();
    h ||= {};
    h.wasm = a.A;
    r();
    a.A = a.B = 0;
});

function q() {
    var a = p.buffer;
    t = new Uint8Array(a);
    u = new Int32Array(a);
    v = new Uint32Array(a);
    w = new Float64Array(a);
    x = new BigInt64Array(a);
}

m || (p = new WebAssembly.Memory({
    initial: 256,
    maximum: 256,
    shared: !0
}), q());

var y = [], z = a => {
    y.push(a);
}, B = ({data: a}) => {
    var b = a._wsc;
    b && A.get(b)(...a.x);
}, D = () => {
    C(0, !l, !m, l && 1);
}, E = {}, G = (a, b, e) => {
    var c = E[a] = new Worker(h.js, {
        name: "em-ww"
    });
    c.postMessage({
        F: a,
        A: F,
        B: p,
        C: b,
        D: e
    });
    c.onmessage = B;
    return !0;
}, H = [ "ok", "not-equal", "timed-out" ], I = 0, J = new Map, K = !Atomics.waitAsync, L = (a, b, e, c, f) => {
    f = Atomics.waitAsync(u, a >> 2, b, f);
    if (!f.async) return H.indexOf(f.value);
    var d = I;
    I = Math.max(0, I + 1 | 0);
    J.set(d, a);
    f.value.then(g => {
        J.delete(d) && A.get(e)(a, b, H.indexOf(g), c);
    });
    return -d;
}, M = () => performance.now(), N = (a, b, e, c) => {
    var f = () => {
        do {
            var d = Atomics.compareExchange(u, a >> 2, 0, 1);
            if (!d) {
                A.get(b)(a, 0, 0, e);
                return;
            }
            var g = Atomics.waitAsync(u, a >> 2, d, c);
        } while (g.value === "not-equal");
        g.async ? g.value.then(f) : A.get(b)(a, d, 2, e);
    };
    setTimeout(f);
}, O = () => navigator.hardwareConcurrency, P = () => performance.now(), Q = () => !1, R = (a, b, e, c, f) => {
    var d = () => {
        var g = b;
        do {
            var k = Atomics.compareExchange(u, a >> 2, g, g - b);
            if (k == g) {
                A.get(e)(a, k, 0, c);
                return;
            }
            g = k;
            k = Atomics.waitAsync(u, a >> 2, k, f);
        } while (k.value === "not-equal");
        k.async ? k.value.then(d) : A.get(e)(a, -1, 2, c);
    };
    setTimeout(d);
}, S = () => {
    Object.values(E).forEach(a => a.terminate());
    E = {};
}, aa = a => {
    E[a] && (E[a].terminate(), delete E[a]);
}, T = [], ba = (a, b, e, c) => {
    a = E[a];
    var f = a.postMessage;
    T.length = 0;
    for (var d; d = t[e++]; ) {
        var g = d != 105;
        g &= d != 112;
        c += g && c % 8 ? 4 : 0;
        T.push(d == 112 ? v[c >> 2] : d == 106 ? x[c >> 3] : d == 105 ? u[c >> 2] : w[c >> 3]);
        c += g ? 8 : 4;
    }
    f.call(a, {
        _wsc: b,
        x: T
    });
}, ca = (a, b) => {
    E[a].postMessage({
        _wsc: b,
        x: []
    });
}, U = (a, b, e) => {
    E[a].postMessage({
        _wsc: b,
        x: [ e ]
    });
}, V = (a, b, e, c) => {
    E[a].postMessage({
        _wsc: b,
        x: [ e, c ]
    });
}, W = (a, b, e, c, f) => {
    E[a].postMessage({
        _wsc: b,
        x: [ e, c, f ]
    });
};

m && (E[0] = globalThis, addEventListener("message", z));

if (K) {
    let a = [];
    function b() {
        var e = performance.now(), c = a.length;
        for (let f = 0; f < c; ++f) {
            let d = a[f], g = e > d[3], k = Atomics.load(d[0], d[1]) != d[2];
            if (g || k) a[f--] = a[--c], a.length = c, d[4](k ? "ok" : "timed-out");
        }
        c && setTimeout(b, 10);
    }
    Atomics.waitAsync = (e, c, f, d) => {
        if (Atomics.load(e, c) != f) return {
            async: !1,
            value: "not-equal"
        };
        if (d <= 0) return {
            async: !1,
            value: "timed-out"
        };
        d = performance.now() + (d || Infinity);
        a[0] || setTimeout(b, 10);
        return {
            async: !0,
            value: new Promise(g => a.push([ e, c, f, d, g ]))
        };
    };
}

function r() {
    Z = {
        n: D,
        l: G,
        o: L,
        b: M,
        d: N,
        t: O,
        c: P,
        m: Q,
        r: R,
        p: S,
        q: aa,
        e: ba,
        s: ca,
        h: U,
        g: V,
        f: W,
        k: U,
        j: V,
        i: W,
        a: p
    };
    WebAssembly.instantiate(h.wasm, {
        a: Z
    }).then(a => {
        var b = (a.instance || a).exports;
        F = a.module || h.wasm;
        X = b.v;
        C = b.x;
        Y = b.y;
        A = b.w;
        m ? (Y(n.F, n.C, n.D), removeEventListener("message", z), y = y.forEach(B), addEventListener("message", B)) : b.u();
        m || X();
    });
}

m || r();