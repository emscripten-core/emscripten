var k = self.Module, l = !!globalThis.WorkerGlobalScope, m = globalThis.name == "em-ww", n, r, x, w, B, A, y, X, G, Y, E, Z, J;

m && (onmessage = a => {
    onmessage = null;
    n = a = a.data;
    r = a.B;
    t();
    k ||= {};
    k.wasm = a.A;
    u();
    a.A = a.B = 0;
});

function t() {
    var a = r.buffer;
    w = new Uint8Array(a);
    x = new Int32Array(a);
    y = new Uint32Array(a);
    A = new Float64Array(a);
    B = new BigInt64Array(a);
}

m || (r = new WebAssembly.Memory({
    initial: 256,
    maximum: 256,
    shared: !0
}), t());

var C = [], D = a => {
    C.push(a);
}, F = ({data: a}) => {
    var c = a._wsc;
    c && E.get(c)(...a.x);
}, H = () => {
    G(0, !l, !m, l && 1);
}, I = {}, K = (a, c, f) => {
    var b = I[a] = new Worker(k.js, {
        name: "em-ww"
    });
    b.postMessage({
        F: a,
        A: J,
        B: r,
        C: c,
        D: f
    });
    b.onmessage = F;
    return !0;
}, L = [ "ok", "not-equal", "timed-out" ], M = 0, O = new Map, P = !Atomics.waitAsync, Q = (a, c, f, b, e) => {
    e = Atomics.waitAsync(x, a >> 2, c, e);
    if (!e.async) return L.indexOf(e.value);
    var d = M;
    M = Math.max(0, M + 1 | 0);
    O.set(d, a);
    e.value.then(h => {
        O.delete(d) && E.get(f)(a, c, L.indexOf(h), b);
    });
    return -d;
}, R = () => performance.now(), S = (a, c, f, b, e, d) => {
    var h = (v, p) => {
        E.get(c)(a, v, p, f);
    }, g, q = a >> 2, N = v => {
        for (;;) {
            var p = e(q, h);
            if (p === void 0) break;
            v !== "timed-out" && g && (b = g - performance.now());
            if (v === "timed-out" || b <= 0) return h(d ?? p, 2);
            !g && b < Infinity && (g = performance.now() + b);
            var z = Atomics.waitAsync(x, q, p, b);
            if (z.value !== "not-equal") {
                z.async ? z.value.then(N) : h(d ?? p, 2);
                break;
            }
        }
    };
    setTimeout(N);
}, aa = (a, c, f, b) => {
    var e;
    S(a, c, f, b, (d, h) => {
        if (!e) {
            var g = Atomics.compareExchange(x, d, 0, 1);
            if (g == 0) return h(0, 0);
            if (b <= 0) return g;
            e = !0;
            if (g == 2) return g;
        }
        return Atomics.exchange(x, d, 2) == 0 ? h(0, 0) : 2;
    });
}, ba = () => navigator.hardwareConcurrency, ca = () => performance.now(), da = () => !1, ea = (a, c, f, b, e) => {
    S(a, f, b, e, (d, h) => {
        for (var g = Atomics.load(x, d); g >= c; ) {
            var q = Atomics.compareExchange(x, d, g, g - c);
            if (q == g) return h(q, 0);
            g = q;
        }
        return g;
    }, -1);
}, fa = () => {
    Object.values(I).forEach(a => a.terminate());
    I = {};
}, ha = a => {
    I[a] && (I[a].terminate(), delete I[a]);
}, T = [], ia = (a, c, f, b) => {
    a = I[a];
    var e = a.postMessage;
    T.length = 0;
    for (var d; d = w[f++]; ) {
        var h = d != 105;
        h &= d != 112;
        b += h && b % 8 ? 4 : 0;
        T.push(d == 112 ? y[b >> 2] : d == 106 ? B[b >> 3] : d == 105 ? x[b >> 2] : A[b >> 3]);
        b += h ? 8 : 4;
    }
    e.call(a, {
        _wsc: c,
        x: T
    });
}, ja = (a, c) => {
    I[a].postMessage({
        _wsc: c,
        x: []
    });
}, U = (a, c, f) => {
    I[a].postMessage({
        _wsc: c,
        x: [ f ]
    });
}, V = (a, c, f, b) => {
    I[a].postMessage({
        _wsc: c,
        x: [ f, b ]
    });
}, W = (a, c, f, b, e) => {
    I[a].postMessage({
        _wsc: c,
        x: [ f, b, e ]
    });
};

m && (I[0] = globalThis, addEventListener("message", D));

if (P) {
    let a = [];
    function c() {
        var f = performance.now(), b = a.length;
        for (let e = 0; e < b; ++e) {
            let d = a[e], h = f > d[3], g = Atomics.load(d[0], d[1]) != d[2];
            if (h || g) a[e--] = a[--b], a.length = b, d[4](g ? "ok" : "timed-out");
        }
        b && setTimeout(c, 10);
    }
    Atomics.waitAsync = (f, b, e, d) => {
        if (Atomics.load(f, b) != e) return {
            async: !1,
            value: "not-equal"
        };
        if (d <= 0) return {
            async: !1,
            value: "timed-out"
        };
        d = performance.now() + (d || Infinity);
        a[0] || setTimeout(c, 10);
        return {
            async: !0,
            value: new Promise(h => a.push([ f, b, e, d, h ]))
        };
    };
}

function u() {
    Z = {
        n: H,
        l: K,
        o: Q,
        b: R,
        d: aa,
        t: ba,
        c: ca,
        m: da,
        r: ea,
        p: fa,
        q: ha,
        e: ia,
        s: ja,
        h: U,
        g: V,
        f: W,
        k: U,
        j: V,
        i: W,
        a: r
    };
    WebAssembly.instantiate(k.wasm, {
        a: Z
    }).then(a => {
        var c = (a.instance || a).exports;
        J = a.module || k.wasm;
        X = c.v;
        G = c.x;
        Y = c.y;
        E = c.w;
        m ? (Y(n.F, n.C, n.D), removeEventListener("message", D), C = C.forEach(F), addEventListener("message", F)) : c.u();
        m || X();
    });
}

m || u();