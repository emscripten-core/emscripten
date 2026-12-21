var c = self.Module, d = !!globalThis.WorkerGlobalScope, e = globalThis.name == "em-ww", f, g, C, p, D, m, E, u;

e && (onmessage = a => {
    onmessage = null;
    f = a = a.data;
    g = a.o;
    c ||= {};
    c.wasm = a.m;
    h();
    a.m = a.o = 0;
});

e || (g = new WebAssembly.Memory({
    initial: 256,
    maximum: 256,
    shared: !0
}));

var k = [], l = a => {
    k.push(a);
}, n = ({data: a}) => {
    var b = a._wsc;
    b && m.get(b)(...a.x);
}, q = () => {
    p(0, !d, !e, d && 1);
}, t = {}, v = (a, b, y) => {
    var r = t[a] = new Worker(c.js, {
        name: "em-ww"
    });
    r.postMessage({
        A: a,
        m: u,
        o: g,
        u: b,
        v: y
    });
    r.onmessage = n;
    return !0;
}, w = performance.timeOrigin, x = () => w + performance.now(), z = () => !1, A = (a, b) => {
    t[a].postMessage({
        _wsc: b,
        x: []
    });
};

e && (t[0] = globalThis, addEventListener("message", l));

function B() {
    console.log("Hello from wasm worker!");
}

function h() {
    E = {
        d: q,
        c: v,
        b: x,
        e: z,
        f: A,
        g: B,
        a: g
    };
    WebAssembly.instantiate(c.wasm, {
        a: E
    }).then(a => {
        var b = (a.instance || a).exports;
        u = a.module || c.wasm;
        C = b.i;
        p = b.k;
        D = b.l;
        m = b.j;
        e ? (D(f.A, f.u, f.v), removeEventListener("message", l), k = k.forEach(n), addEventListener("message", n)) : b.h();
        e || C();
    });
}

e || h();