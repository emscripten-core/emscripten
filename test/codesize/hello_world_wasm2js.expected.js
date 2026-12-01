var d = Module, g, h = new TextDecoder, k, l;

function e(b) {
    this.exports = function(q) {
        function u(r, a, m) {
            for (var v, p = 0, t = a, w = m.length, x = a + (w * 3 >> 2) - (m[w - 2] == "=") - (m[w - 1] == "="); p < w; p += 4) a = c[m.charCodeAt(p + 1)], 
            v = c[m.charCodeAt(p + 2)], r[t++] = c[m.charCodeAt(p)] << 2 | a >> 4, t < x && (r[t++] = a << 4 | v >> 2), 
            t < x && (r[t++] = v << 6 | c[m.charCodeAt(p + 3)]);
            return r;
        }
        for (var n, c = new Uint8Array(123), f = 25; f >= 0; --f) c[48 + f] = 52 + f, c[65 + f] = f, 
        c[97 + f] = 26 + f;
        c[43] = 62;
        c[47] = 63;
        return function(r) {
            var a = new ArrayBuffer(16908288), m = new Uint8Array(a), v = r.a.a;
            n = m;
            u(n, 1024, "aGVsbG8h");
            return {
                b: Object.create(Object.prototype, {
                    grow: {},
                    buffer: {
                        get: function() {
                            return a;
                        }
                    }
                }),
                c: function(p, t) {
                    v(1024);
                    return 0;
                }
            };
        }(q);
    }(b);
}

(function(b, q) {
    return {
        then: function(u) {
            u({
                instance: new e(q)
            });
        }
    };
})(d.wasm, {
    a: {
        a: b => {
            var q = console, u = q.log;
            if (b) {
                for (var n = b, c = g, f = n + void 0; c[n] && !(n >= f); ) ++n;
                b = h.decode(g.subarray(b, n));
            } else b = "";
            u.call(q, b);
        }
    }
}).then(b => {
    b = b.instance.exports;
    k = b.c;
    l = b.b;
    g = new Uint8Array(l.buffer);
    k();
});