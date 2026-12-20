/* Compiles the 3D view's shaders (GLSL ES 3.00 made by
   tools/build_scene3d_shaders.py --gles) in a WebGL2 context of its own and
   reports whether each program the 3D view uses compiles, links and draws,
   and how long each part takes. webshader.html runs it on its own; the game
   page runs it when opened with ?shadertest=1. It never touches any other
   canvas or context.

   The work runs in a worker on an OffscreenCanvas where the browser has
   them, so the page keeps its clock going and a stage that never finishes
   can be stopped by stopping the worker; otherwise, or with worker=0, it
   runs on the page itself, where a call the browser does not return from
   cannot be stopped. Every stage (vertex compile, fragment compile, link,
   first draw, each further target) has a time limit, 120 s unless the page
   is opened with limit=<seconds>. only=<key,key> runs the programs named
   (keys in PROGRAMS below) and nopar=1 leaves KHR_parallel_shader_compile
   unused.

   WebShaderTest.start(shaders, element[, { query }]) takes { name: { stage, source } },
   shows the results in element as they come (a table and a block of plain
   text with a Copy button) and resolves to them once finished, also logging
   them to the console as one line beginning "WEBSHADER_RESULT ". */
function webshaderMain() {
    'use strict';

    var IN_WORKER = typeof document === 'undefined';

    /* The vertex and fragment shader pairs scene3d_gpu.c makes pipelines
       from, with the colour targets the 3D view draws them into, small ones
       first. Each program is drawn again into the other targets the same
       shaders are used with, since a browser may build its shader again for
       a different set of targets. The ones whose uses begin with "none" are
       not ones the 3D view draws with. Of those, "scene-vertex" is the
       scene's vertex shader with a fragment shader that only takes its
       outputs, to show the vertex shader's share of the cost. */
    var PROGRAMS = [
        { key: 'contact', name: 'contact', vs: 'kScene3dScreenVert', fs: 'kScene3dContactFrag',
          depth: false, targets: ['rgba16f'], variants: [],
          uses: 'contact shadow pipeline' },
        { key: 'bloom', name: 'bloom', vs: 'kScene3dScreenVert', fs: 'kScene3dBloomFrag',
          depth: false, targets: ['rgba16f'], variants: [],
          uses: 'bloom pipeline' },
        { key: 'sky-low', name: 'sky below ultra', vs: 'kScene3dScreenVert', fs: 'kScene3dSkyFragLow',
          depth: true, targets: ['rgba8'], variants: [['rgba16f']], cut: true,
          uses: 'none yet (the sky built for low to high quality)' },
        { key: 'final-high', name: 'final below ultra', vs: 'kScene3dScreenVert',
          fs: 'kScene3dFinalFragHigh', depth: false, targets: ['rgba8'], variants: [['rgba16f']],
          cut: true, uses: 'none yet (final built for medium and high quality; low has none)' },
        { key: 'scene-low-plain-ground', name: 'scene low, plain look, ground only',
          vs: 'kScene3dVert', fs: 'kScene3dFragLowPlainGround', depth: true, targets: ['rgba8'],
          variants: [], cut: true, uses: 'none (measuring only: draws everything as ground)' },
        { key: 'scene-vertex', name: 'scene vertex only', vs: 'kScene3dVert',
          fs: 'kScene3dVertOnlyFrag', depth: true, targets: ['rgba8'], variants: [],
          uses: 'none (diagnostic: the scene vertex shader with a trivial fragment shader)' },
        { key: 'final', name: 'final', vs: 'kScene3dScreenVert', fs: 'kScene3dFinalFrag',
          depth: false, targets: ['rgba8'], variants: [['rgba16f']],
          uses: 'final and soft pipelines' },
        { key: 'sky', name: 'sky', vs: 'kScene3dScreenVert', fs: 'kScene3dSkyFrag',
          depth: true, targets: ['rgba8'], variants: [['rgba16f'], ['rgba16f', 'r32f:off']],
          uses: 'sky pipelines' },
        { key: 'scene-low-plain', name: 'scene low, plain look', vs: 'kScene3dVert',
          fs: 'kScene3dFragLowPlain', depth: true, targets: ['rgba8'], variants: [], cut: true,
          uses: 'none (measuring only: no miniature look)' },
        { key: 'scene-low-water', name: 'scene low, water only', vs: 'kScene3dVert',
          fs: 'kScene3dFragLowWater', depth: true, targets: ['rgba8'], variants: [], cut: true,
          uses: 'none (measuring only: draws everything as water)' },
        { key: 'scene-low-ground', name: 'scene low, ground only', vs: 'kScene3dVert',
          fs: 'kScene3dFragLowGround', depth: true, targets: ['rgba8'], variants: [], cut: true,
          uses: 'none (measuring only: draws everything as ground)' },
        { key: 'scene-low', name: 'scene low (and medium)', vs: 'kScene3dVert', fs: 'kScene3dFragLow',
          depth: true, targets: ['rgba8'], variants: [['rgba16f'], []], cut: true,
          uses: 'none yet (the scene built for low and medium quality, which need the same code)' },
        { key: 'scene-high', name: 'scene high', vs: 'kScene3dVert', fs: 'kScene3dFragHigh',
          depth: true, targets: ['rgba8'], variants: [['rgba16f'], []], cut: true,
          uses: 'none yet (the scene built for low to high quality)' },
        { key: 'scene', name: 'scene', vs: 'kScene3dVert', fs: 'kScene3dFrag',
          depth: true, targets: ['rgba8'], variants: [['rgba16f'], []],
          uses: 'main, thin, bright and shadow pipelines' },
        { key: 'scene-distance', name: 'scene with distances', vs: 'kScene3dVert',
          fs: 'kScene3dFragDistance', depth: true, targets: ['rgba16f', 'r32f'], variants: [],
          uses: 'ultra quality pipelines' }
    ];

    var SIZE = 16;
    var LIMITS = ['MAX_TEXTURE_SIZE', 'MAX_ARRAY_TEXTURE_LAYERS', 'MAX_SAMPLES',
        'MAX_DRAW_BUFFERS', 'MAX_COMBINED_TEXTURE_IMAGE_UNITS',
        'MAX_TEXTURE_IMAGE_UNITS', 'MAX_VERTEX_TEXTURE_IMAGE_UNITS',
        'MAX_UNIFORM_BLOCK_SIZE', 'MAX_FRAGMENT_UNIFORM_VECTORS',
        'MAX_VERTEX_UNIFORM_VECTORS', 'MAX_VARYING_VECTORS',
        'MAX_FRAGMENT_UNIFORM_BLOCKS', 'MAX_VERTEX_UNIFORM_BLOCKS'];
    var EXTENSIONS = ['EXT_color_buffer_float', 'EXT_color_buffer_half_float',
        'OES_texture_float_linear', 'EXT_float_blend',
        'KHR_parallel_shader_compile', 'WEBGL_debug_renderer_info'];

    function now() { return performance.now(); }
    function ms(t) { return Math.round(t * 10) / 10; }
    function sleep(t) {
        return new Promise(function (resolve) { setTimeout(resolve, t); });
    }
    function specFor(key) {
        for (var i = 0; i < PROGRAMS.length; i++) {
            if (PROGRAMS[i].key === key) return PROGRAMS[i];
        }
        return null;
    }

    /* A fragment shader that takes every output of the vertex shader and
       does nothing else with them. */
    function trivialFragmentFor(vertexSource) {
        var ins = [], uses = [];
        var re = /^(flat\s+)?out\s+(?:highp\s+|mediump\s+|lowp\s+)?(\w+)\s+(wb_v\d+);/mg;
        var m;
        while ((m = re.exec(vertexSource))) {
            ins.push((m[1] || '') + 'in highp ' + m[2] + ' ' + m[3] + ';');
            uses.push(m[2] === 'float' ? m[3] : m[3] + '.x');
        }
        return '#version 300 es\nprecision highp float;\nprecision highp int;\n\n' +
            ins.join('\n') + '\nlayout(location = 0) out highp vec4 wb_o0;\n\n' +
            'void main()\n{\n    wb_o0 = vec4(' + (uses.length ? uses.join(' + ') : '0.0') +
            ');\n}\n';
    }

    function contextInfo(gl) {
        var info = { userAgent: navigator.userAgent, limits: {}, extensions: {} };
        info.vendor = gl.getParameter(gl.VENDOR);
        info.renderer = gl.getParameter(gl.RENDERER);
        info.version = gl.getParameter(gl.VERSION);
        info.glslVersion = gl.getParameter(gl.SHADING_LANGUAGE_VERSION);
        var dbg = gl.getExtension('WEBGL_debug_renderer_info');
        if (dbg) {
            info.unmaskedVendor = gl.getParameter(dbg.UNMASKED_VENDOR_WEBGL);
            info.unmaskedRenderer = gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL);
        }
        LIMITS.forEach(function (name) {
            info.limits[name] = gl.getParameter(gl[name]);
        });
        EXTENSIONS.forEach(function (name) {
            info.extensions[name] = gl.getExtension(name) !== null;
        });
        return info;
    }

    /* One texture of each kind a sampler uniform can need, 1x1, for every
       sampler of a program to read. */
    function makeDummyTextures(gl) {
        function tex(target, setup) {
            var t = gl.createTexture();
            gl.bindTexture(target, t);
            setup();
            gl.texParameteri(target, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
            gl.texParameteri(target, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
            gl.bindTexture(target, null);
            return { target: target, texture: t };
        }
        var px = new Uint8Array([128, 128, 128, 255]);
        var d = {};
        d[gl.SAMPLER_2D] = tex(gl.TEXTURE_2D, function () {
            gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, px);
        });
        d[gl.SAMPLER_2D_ARRAY] = tex(gl.TEXTURE_2D_ARRAY, function () {
            gl.texImage3D(gl.TEXTURE_2D_ARRAY, 0, gl.RGBA8, 1, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, px);
        });
        d[gl.SAMPLER_3D] = tex(gl.TEXTURE_3D, function () {
            gl.texImage3D(gl.TEXTURE_3D, 0, gl.RGBA8, 1, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, px);
        });
        d[gl.SAMPLER_CUBE] = tex(gl.TEXTURE_CUBE_MAP, function () {
            for (var f = 0; f < 6; f++) {
                gl.texImage2D(gl.TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, gl.RGBA8, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, px);
            }
        });
        d[gl.SAMPLER_2D_SHADOW] = tex(gl.TEXTURE_2D, function () {
            gl.texImage2D(gl.TEXTURE_2D, 0, gl.DEPTH_COMPONENT24, 1, 1, 0, gl.DEPTH_COMPONENT, gl.UNSIGNED_INT, new Uint32Array([0x7fffffff]));
            gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE);
        });
        d[gl.INT_SAMPLER_2D] = tex(gl.TEXTURE_2D, function () {
            gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8I, 1, 1, 0, gl.RGBA_INTEGER, gl.BYTE, new Int8Array(4));
        });
        d[gl.UNSIGNED_INT_SAMPLER_2D] = tex(gl.TEXTURE_2D, function () {
            gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8UI, 1, 1, 0, gl.RGBA_INTEGER, gl.UNSIGNED_BYTE, new Uint8Array(4));
        });
        return d;
    }

    /* A small framebuffer with the given colour targets (none for a depth
       pass), and depth if asked. Returns null if a format cannot be drawn
       into here. */
    function makeTarget(gl, formats, depth) {
        var internal = { rgba8: gl.RGBA8, rgba16f: gl.RGBA16F, r32f: gl.R32F };
        var fb = gl.createFramebuffer();
        gl.bindFramebuffer(gl.FRAMEBUFFER, fb);
        var made = [], buffers = [];
        formats.forEach(function (f, i) {
            /* ":off" is a target the shader does not write, as the image of
               distances is under the sky (write mask 0 in scene3d_gpu.c). */
            var off = /:off$/.test(f);
            var rb = gl.createRenderbuffer();
            gl.bindRenderbuffer(gl.RENDERBUFFER, rb);
            gl.renderbufferStorage(gl.RENDERBUFFER, internal[f.replace(/:off$/, '')], SIZE, SIZE);
            gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0 + i, gl.RENDERBUFFER, rb);
            made.push(rb);
            buffers.push(off ? gl.NONE : gl.COLOR_ATTACHMENT0 + i);
        });
        if (depth || formats.length === 0) {
            var db = gl.createRenderbuffer();
            gl.bindRenderbuffer(gl.RENDERBUFFER, db);
            gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, SIZE, SIZE);
            gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, db);
            made.push(db);
        }
        gl.drawBuffers(buffers.length ? buffers : [gl.NONE]);
        if (formats.length === 0) gl.readBuffer(gl.NONE);
        var status = gl.checkFramebufferStatus(gl.FRAMEBUFFER);
        var target = { fb: fb, renderbuffers: made, formats: formats, depth: depth || formats.length === 0 };
        if (status !== gl.FRAMEBUFFER_COMPLETE) {
            freeTarget(gl, target);
            gl.bindFramebuffer(gl.FRAMEBUFFER, null);
            return null;
        }
        return target;
    }

    function freeTarget(gl, target) {
        target.renderbuffers.forEach(function (rb) { gl.deleteRenderbuffer(rb); });
        gl.deleteFramebuffer(target.fb);
    }

    /* The formats asked for, or RGBA8 in place of each float format the
       browser cannot draw into. */
    function targetFor(gl, formats, depth, notes) {
        var t = makeTarget(gl, formats, depth);
        if (t) return t;
        var fallback = formats.map(function (f) {
            return /:off$/.test(f) ? 'rgba8:off' : 'rgba8';
        });
        notes.push('[' + formats.join('+') + '] not drawable here, used [' + fallback.join('+') + ']');
        return makeTarget(gl, fallback, depth);
    }

    /* Every uniform block bound to a zeroed buffer of its size, every sampler
       to a dummy texture of its kind, every vertex input to a buffer of
       zeroes. Returns what was made, to free afterwards. */
    function bindResources(gl, prog, dummies, notes) {
        var made = { buffers: [], vao: gl.createVertexArray() };
        gl.useProgram(prog);
        var blocks = gl.getProgramParameter(prog, gl.ACTIVE_UNIFORM_BLOCKS);
        for (var b = 0; b < blocks; b++) {
            var size = gl.getActiveUniformBlockParameter(prog, b, gl.UNIFORM_BLOCK_DATA_SIZE);
            var buf = gl.createBuffer();
            gl.bindBuffer(gl.UNIFORM_BUFFER, buf);
            gl.bufferData(gl.UNIFORM_BUFFER, new Uint8Array(size), gl.STATIC_DRAW);
            gl.uniformBlockBinding(prog, b, b);
            gl.bindBufferBase(gl.UNIFORM_BUFFER, b, buf);
            made.buffers.push(buf);
            notes.push('block ' + gl.getActiveUniformBlockName(prog, b) + ' ' + size + ' bytes');
        }
        var uniforms = gl.getProgramParameter(prog, gl.ACTIVE_UNIFORMS);
        var unit = 0;
        for (var u = 0; u < uniforms; u++) {
            var info = gl.getActiveUniform(prog, u);
            var dummy = dummies[info.type];
            if (!dummy) continue;
            gl.activeTexture(gl.TEXTURE0 + unit);
            gl.bindTexture(dummy.target, dummy.texture);
            gl.uniform1i(gl.getUniformLocation(prog, info.name), unit);
            unit++;
        }
        notes.push(unit + ' samplers');
        gl.bindVertexArray(made.vao);
        var attrs = gl.getProgramParameter(prog, gl.ACTIVE_ATTRIBUTES);
        var sizes = {};
        sizes[gl.FLOAT] = 1; sizes[gl.FLOAT_VEC2] = 2;
        sizes[gl.FLOAT_VEC3] = 3; sizes[gl.FLOAT_VEC4] = 4;
        for (var a = 0; a < attrs; a++) {
            var ai = gl.getActiveAttrib(prog, a);
            var loc = gl.getAttribLocation(prog, ai.name);
            if (loc < 0) continue;
            var vb = gl.createBuffer();
            gl.bindBuffer(gl.ARRAY_BUFFER, vb);
            gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(3 * 4), gl.STATIC_DRAW);
            gl.enableVertexAttribArray(loc);
            gl.vertexAttribPointer(loc, sizes[ai.type] || 4, gl.FLOAT, false, 0, 0);
            made.buffers.push(vb);
        }
        return made;
    }

    function freeResources(gl, made) {
        gl.bindVertexArray(null);
        gl.deleteVertexArray(made.vao);
        made.buffers.forEach(function (b) { gl.deleteBuffer(b); });
    }

    /* One triangle into the target, then read one pixel back, which waits
       for the drawing to finish. Times the two separately. */
    function drawOnce(gl, target, out) {
        gl.bindFramebuffer(gl.FRAMEBUFFER, target.fb);
        gl.viewport(0, 0, SIZE, SIZE);
        if (target.depth) {
            gl.enable(gl.DEPTH_TEST);
            gl.depthFunc(gl.LEQUAL);
            gl.clear(gl.DEPTH_BUFFER_BIT);
        } else {
            gl.disable(gl.DEPTH_TEST);
        }
        var t0 = now();
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        var t1 = now();
        var pixel = null;
        if (target.formats.length) {
            gl.readBuffer(gl.COLOR_ATTACHMENT0);
            if (target.formats[0] === 'rgba8') {
                pixel = new Uint8Array(4);
                gl.readPixels(SIZE / 2, SIZE / 2, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, pixel);
            } else {
                pixel = new Float32Array(4);
                gl.readPixels(SIZE / 2, SIZE / 2, 1, 1, gl.RGBA, gl.FLOAT, pixel);
            }
        } else {
            /* Nothing to read in a depth pass: reading a pixel of another
               framebuffer waits for the draw all the same. */
            if (!gl.wsSyncTarget) gl.wsSyncTarget = makeTarget(gl, ['rgba8'], false);
            gl.bindFramebuffer(gl.FRAMEBUFFER, gl.wsSyncTarget.fb);
            gl.readPixels(0, 0, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(4));
        }
        var t2 = now();
        out.drawMs = ms(t1 - t0);
        out.readPixelsMs = ms(t2 - t1);
        out.pixel = pixel ? Array.prototype.map.call(pixel, function (v) {
            return Math.round(v * 1000) / 1000;
        }) : null;
        var err = gl.getError();
        out.glError = err === gl.NO_ERROR ? null : '0x' + err.toString(16);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    }

    function Stop(kind, stage, after) {
        this.kind = kind;    /* 'timeout' or 'lost' */
        this.stage = stage;
        this.after = after;
    }

    /* Compiles, links and draws one program, one stage at a time. env holds
       the context (gl), the parallel extension or null, the dummy textures
       and the limit; hooks.stage(stage, result) is told each stage as it
       starts and is waited for, so a page can show it before a call that
       may not return for a long time. Resolves to the result, which says
       how far it got. */
    async function runProgram(env, spec, shaders, hooks) {
        var gl = env.gl;
        var vsSrc = shaders[spec.vs] ? shaders[spec.vs].source : null;
        var fsSrc = shaders[spec.fs] ? shaders[spec.fs].source : null;
        var r = { key: spec.key, name: spec.name, vs: spec.vs, fs: spec.fs, uses: spec.uses,
                  vsBytes: vsSrc ? vsSrc.length : 0, fsBytes: fsSrc ? fsSrc.length : 0,
                  thread: env.thread, parallel: !!env.parallel, stages: {}, notes: [],
                  blockedMs: 0, outcome: 'running' };
        if (!vsSrc || !fsSrc) {
            r.outcome = 'error: source missing';
            return r;
        }
        var tStart = now();
        var stage = null, stageStart = 0;
        var objects = { shaders: [] };

        async function begin(name) {
            stage = name;
            stageStart = now();
            r.stage = name;
            await hooks.stage(name, r);
        }
        /* A call that may block: its time goes to the record's field and to
           the time the thread was held. */
        function timed(rec, field, fn) {
            var t = now();
            var v = fn();
            var d = now() - t;
            rec[field] = ms((rec[field] || 0) + d);
            r.blockedMs += d;
            return v;
        }
        function checkLost() {
            if (gl.isContextLost() || env.lost) {
                throw new Stop('lost', stage, now() - stageStart);
            }
        }
        function checkLimit() {
            if (now() - stageStart > env.limitMs) {
                throw new Stop('timeout', stage, now() - stageStart);
            }
        }
        /* With the parallel extension, ask whether the work is done until it
           is, giving the thread back between asks. */
        async function waitDone(obj, isProgram, rec) {
            if (!env.parallel) return;
            var tw = now();
            var polls = 0;
            for (;;) {
                var done = timed(rec, 'pollMs', function () {
                    return isProgram
                        ? gl.getProgramParameter(obj, env.parallel.COMPLETION_STATUS_KHR)
                        : gl.getShaderParameter(obj, env.parallel.COMPLETION_STATUS_KHR);
                });
                if (done) break;
                checkLost();
                checkLimit();
                polls++;
                await sleep(polls < 20 ? 0 : 20);
            }
            rec.waitMs = ms(now() - tw);
            rec.polls = polls;
        }
        function finishStage(rec) {
            rec.ms = ms(now() - stageStart);
            if (rec.ms > env.limitMs) {
                r.notes.push(stage + ' went past the limit inside one call, which could not be stopped');
            }
        }

        async function compile(type, src, name, key) {
            await begin(name);
            var rec = { bytes: src.length };
            r.stages[key] = rec;
            var sh = gl.createShader(type);
            objects.shaders.push(sh);
            gl.shaderSource(sh, src);
            timed(rec, 'callMs', function () { gl.compileShader(sh); });
            await waitDone(sh, false, rec);
            var ok = timed(rec, 'statusMs', function () {
                return gl.getShaderParameter(sh, gl.COMPILE_STATUS);
            });
            checkLost();
            rec.ok = !!ok;
            rec.log = gl.getShaderInfoLog(sh) || '';
            finishStage(rec);
            return sh;
        }

        try {
            var vs = await compile(gl.VERTEX_SHADER, vsSrc, 'compiling vertex shader', 'vertex');
            var fs = await compile(gl.FRAGMENT_SHADER, fsSrc, 'compiling fragment shader', 'fragment');
            if (!r.stages.vertex.ok || !r.stages.fragment.ok) {
                r.outcome = (r.stages.vertex.ok ? 'fragment' : 'vertex') + ' compile failed';
            } else {
                await begin('linking');
                var lrec = {};
                r.stages.link = lrec;
                var prog = gl.createProgram();
                objects.program = prog;
                gl.attachShader(prog, vs);
                gl.attachShader(prog, fs);
                timed(lrec, 'callMs', function () { gl.linkProgram(prog); });
                await waitDone(prog, true, lrec);
                var linked = timed(lrec, 'statusMs', function () {
                    return gl.getProgramParameter(prog, gl.LINK_STATUS);
                });
                checkLost();
                lrec.ok = !!linked;
                lrec.log = gl.getProgramInfoLog(prog) || '';
                finishStage(lrec);
                if (!linked) {
                    r.outcome = 'link failed';
                } else {
                    await begin('first draw');
                    var drec = {};
                    r.stages.draw = drec;
                    var res = timed(drec, 'setupMs', function () {
                        return bindResources(gl, prog, env.dummies, r.notes);
                    });
                    objects.resources = res;
                    var target = targetFor(gl, spec.targets, spec.depth, r.notes);
                    if (!target) {
                        r.outcome = 'error: no framebuffer could be made';
                    } else {
                        drec.target = target.formats.join('+') + (target.depth ? '+depth' : '');
                        drawOnce(gl, target, drec);
                        r.blockedMs += (drec.drawMs || 0) + (drec.readPixelsMs || 0);
                        freeTarget(gl, target);
                        checkLost();
                        finishStage(drec);
                        r.variants = [];
                        for (var v = 0; v < spec.variants.length; v++) {
                            var label = spec.variants[v].length ? spec.variants[v].join('+') : 'depth only';
                            await begin('drawing into ' + label);
                            var out = { target: label };
                            r.variants.push(out);
                            var vt = targetFor(gl, spec.variants[v], spec.depth, r.notes);
                            if (vt) {
                                drawOnce(gl, vt, out);
                                r.blockedMs += (out.drawMs || 0) + (out.readPixelsMs || 0);
                                freeTarget(gl, vt);
                            } else {
                                out.error = 'no framebuffer';
                            }
                            checkLost();
                            finishStage(out);
                        }
                        r.outcome = drec.glError ? 'GL error ' + drec.glError + ' after the draw' : 'ok';
                    }
                }
            }
        } catch (err) {
            if (err instanceof Stop) {
                var secs = Math.round(err.after / 1000);
                if (err.kind === 'timeout') {
                    r.outcome = 'timed out in ' + err.stage + ' after ' + secs + ' s';
                    r.timedOut = true;
                } else {
                    r.outcome = 'context lost in ' + err.stage + ' after ' + secs + ' s';
                    r.contextLost = true;
                }
            } else {
                r.outcome = 'error in ' + stage + ': ' + String(err && err.stack || err);
            }
        }
        r.totalMs = ms(now() - tStart);
        r.blockedMs = ms(r.blockedMs);
        delete r.stage;
        if (!r.timedOut && !r.contextLost) {
            /* What timed out is left as it is: the browser may still be
               working on it. */
            if (objects.resources) freeResources(gl, objects.resources);
            gl.useProgram(null);
            if (objects.program) gl.deleteProgram(objects.program);
            objects.shaders.forEach(function (s) { gl.deleteShader(s); });
        }
        return r;
    }

    /* A WebGL2 context on canvas, with what runProgram needs. */
    function makeEnv(canvas, opts, thread) {
        var gl = canvas.getContext('webgl2', { antialias: false, depth: false, stencil: false,
                                               alpha: true, preserveDrawingBuffer: false,
                                               powerPreference: 'high-performance' });
        if (!gl) return null;
        var env = { gl: gl, thread: thread, limitMs: opts.limitMs, lost: false };
        canvas.addEventListener('webglcontextlost', function (e) {
            e.preventDefault();
            env.lost = true;
        });
        env.info = contextInfo(gl);
        env.parallel = opts.nopar ? null : gl.getExtension('KHR_parallel_shader_compile');
        env.dummies = makeDummyTextures(gl);
        return env;
    }

    /* ---- WebGPU ---- */

    var GPU_FORMATS = { rgba8: 'rgba8unorm', rgba16f: 'rgba16float', r32f: 'r32float' };
    var GPU_DEPTH = 'depth32float';
    var GPU_UNIFORM_BYTES = 16384;
    /* What the 3D view's shaders need beyond nothing, against the adapter's
       limits. */
    var GPU_NEEDS = { maxBindGroups: 4, maxSampledTexturesPerShaderStage: 8,
                      maxSamplersPerShaderStage: 8, maxUniformBuffersPerShaderStage: 2,
                      maxInterStageShaderVariables: 12, maxVertexAttributes: 5,
                      maxColorAttachments: 2, maxColorAttachmentBytesPerSample: 12,
                      maxUniformBufferBindingSize: GPU_UNIFORM_BYTES };
    var GPU_VERTEX_FORMATS = {
        'f32': ['float32', 4], 'vec2<f32>': ['float32x2', 8], 'vec3<f32>': ['float32x3', 12],
        'vec4<f32>': ['float32x4', 16], 'u32': ['uint32', 4], 'vec2<u32>': ['uint32x2', 8],
        'vec3<u32>': ['uint32x3', 12], 'vec4<u32>': ['uint32x4', 16], 'i32': ['sint32', 4],
        'vec2<i32>': ['sint32x2', 8], 'vec3<i32>': ['sint32x3', 12], 'vec4<i32>': ['sint32x4', 16]
    };

    /* The resources a WGSL module declares: { group, binding, kind }. */
    function wgslBindings(src) {
        var out = [];
        var re = /@group\((\d+)\)\s*@binding\((\d+)\)\s*var(<uniform>)?\s+\w+\s*:\s*([^;]+);/g;
        var m;
        while ((m = re.exec(src))) {
            var type = m[4].trim();
            out.push({ group: +m[1], binding: +m[2], type: type,
                       kind: m[3] ? 'uniform'
                           : type === 'sampler' ? 'sampler'
                           : type === 'sampler_comparison' ? 'comparison'
                           : /^texture_depth/.test(type) ? 'depth'
                           : /^texture_2d_array/.test(type) ? 'array' : 'texture' });
        }
        return out;
    }

    /* The vertex inputs of a WGSL vertex shader's main: { location, type }. */
    function wgslVertexInputs(src) {
        var m = /@vertex\s*fn\s+main\s*\(([\s\S]*?)\)\s*->/.exec(src);
        var out = [];
        if (!m) return out;
        var re = /@location\((\d+)\)\s*(?:@interpolate\([^)]*\)\s*)?\w+\s*:\s*([\w<>]+)/g;
        var a;
        while ((a = re.exec(m[1]))) out.push({ location: +a[1], type: a[2] });
        return out;
    }

    /* The WGSL form of trivialFragmentFor. */
    function trivialWgslFragmentFor(vertexSource) {
        var m = /struct VertexOutput \{([^}]*)\}/.exec(vertexSource);
        var fields = [], uses = [];
        if (m) {
            m[1].split(',').forEach(function (line) {
                var f = /@location\((\d+)\)\s*((?:@interpolate\([^)]*\)\s*)?)(\w+)\s*:\s*([\w<>]+)/.exec(line);
                if (!f) return;
                fields.push('    @location(' + f[1] + ') ' + f[2] + f[3] + ': ' + f[4] + ',');
                uses.push(f[4] === 'f32' ? 'i.' + f[3] : 'f32(i.' + f[3] + '.x)');
            });
        }
        return 'struct Inputs {\n' + fields.join('\n') + '\n}\n\n@fragment\n' +
            'fn main(i: Inputs) -> @location(0) vec4<f32> {\n    return vec4<f32>(' +
            (uses.length ? uses.join(' + ') : '0.0') + ');\n}\n';
    }

    function gpuAdapterInfo(adapter, info) {
        var a = adapter.info;
        info.adapter = {};
        if (a) {
            ['vendor', 'architecture', 'device', 'description', 'backendType', 'adapterType',
             'driverDescription', 'type', 'isFallbackAdapter', 'subgroupMinSize',
             'subgroupMaxSize'].forEach(function (k) {
                if (a[k] !== undefined && a[k] !== '') info.adapter[k] = a[k];
            });
        }
        if (adapter.isFallbackAdapter !== undefined) info.adapter.isFallbackAdapter = adapter.isFallbackAdapter;
        info.features = [];
        adapter.features.forEach(function (f) { info.features.push(f); });
        info.features.sort();
        info.limits = {};
        for (var k in adapter.limits) {
            if (typeof adapter.limits[k] === 'number') info.limits[k] = adapter.limits[k];
        }
        info.missing = [];
        Object.keys(GPU_NEEDS).forEach(function (k) {
            if (!(info.limits[k] >= GPU_NEEDS[k])) {
                info.missing.push(k + ' ' + info.limits[k] + ' < ' + GPU_NEEDS[k]);
            }
        });
    }

    /* A WebGPU device, with what runGpuProgram needs; or { error }. */
    async function makeGpuEnv(opts, thread) {
        if (typeof navigator === 'undefined' || !navigator.gpu) {
            return { error: 'no navigator.gpu here (WebGPU is off or not offered' +
                     (thread === 'worker' ? ' in a worker' : '') + ')' };
        }
        var adapter = await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' });
        if (!adapter) return { error: 'requestAdapter gave no adapter' };
        var info = { api: 'webgpu', userAgent: navigator.userAgent };
        gpuAdapterInfo(adapter, info);
        if (navigator.gpu.wgslLanguageFeatures) {
            info.wgslLanguageFeatures = [];
            navigator.gpu.wgslLanguageFeatures.forEach(function (f) { info.wgslLanguageFeatures.push(f); });
        }
        var device = await adapter.requestDevice({ label: 'webshader' });
        var env = { api: 'webgpu', device: device, thread: thread, limitMs: opts.limitMs,
                    lost: false, info: info, uncaptured: [], strict: !!opts.strict };
        env.lostPromise = device.lost.then(function (e) {
            env.lost = true;
            env.lostInfo = (e.reason || 'unknown') + ': ' + e.message;
            return env.lostInfo;
        });
        device.addEventListener('uncapturederror', function (e) {
            if (env.uncaptured.length < 20) env.uncaptured.push(String(e.error && e.error.message));
        });
        var tex = device.createTexture({ size: [4, 4, 1], format: 'rgba8unorm',
                                         usage: GPUTextureUsage.TEXTURE_BINDING });
        var arr = device.createTexture({ size: [4, 4, 2], format: 'rgba8unorm',
                                         usage: GPUTextureUsage.TEXTURE_BINDING });
        env.dummies = {
            texture: tex.createView(),
            array: arr.createView({ dimension: '2d-array' }),
            sampler: device.createSampler({ magFilter: 'linear', minFilter: 'linear',
                                            mipmapFilter: 'linear' }),
            buffer: device.createBuffer({ size: GPU_UNIFORM_BYTES,
                                          usage: GPUBufferUsage.UNIFORM })
        };
        return env;
    }

    function halfToFloat(h) {
        var s = h & 0x8000 ? -1 : 1, e = (h >> 10) & 31, f = h & 1023;
        if (e === 0) return s * Math.pow(2, -14) * (f / 1024);
        if (e === 31) return f ? NaN : s * Infinity;
        return s * Math.pow(2, e - 15) * (1 + f / 1024);
    }

    /* runProgram for WebGPU: makes each stage's shader module and asks for
       its compilation messages, makes the render pipeline with
       createRenderPipelineAsync (where the browser compiles the shaders for
       the GPU), then draws one triangle with every binding bound to a dummy
       and waits for the GPU to finish it. Each further set of targets is a
       pipeline of its own in WebGPU, so each is made and drawn with too. */
    async function runGpuProgram(env, spec, shaders, hooks) {
        var device = env.device;
        var vsSrc = shaders[spec.vs] ? shaders[spec.vs].wgsl : null;
        var fsSrc = shaders[spec.fs] ? shaders[spec.fs].wgsl : null;
        if (env.strict) {
            vsSrc = vsSrc && vsSrc.replace(/^diagnostic\(off, derivative_uniformity\);\n/m, '');
            fsSrc = fsSrc && fsSrc.replace(/^diagnostic\(off, derivative_uniformity\);\n/m, '');
        }
        var r = { key: spec.key, name: spec.name, vs: spec.vs, fs: spec.fs, uses: spec.uses,
                  api: 'webgpu', vsBytes: vsSrc ? vsSrc.length : 0, fsBytes: fsSrc ? fsSrc.length : 0,
                  thread: env.thread, stages: {}, notes: [], blockedMs: 0, outcome: 'running' };
        if (!vsSrc || !fsSrc) {
            r.outcome = 'error: WGSL source missing';
            return r;
        }
        var tStart = now();
        var stage = null, stageStart = 0;
        var made = [];

        async function begin(name) {
            stage = name;
            stageStart = now();
            r.stage = name;
            await hooks.stage(name, r);
        }
        /* Waits for promise, but no longer than the stage's limit or the
           device's life. */
        function limited(promise) {
            var timer = null;
            var left = Math.max(0, env.limitMs - (now() - stageStart));
            var out = Promise.race([
                promise,
                new Promise(function (resolve, reject) {
                    timer = setTimeout(function () {
                        reject(new Stop('timeout', stage, now() - stageStart));
                    }, left);
                }),
                env.lostPromise.then(function () {
                    throw new Stop('lost', stage, now() - stageStart);
                })
            ]);
            return out.finally(function () { clearTimeout(timer); });
        }
        function pushScopes() {
            device.pushErrorScope('validation');
            device.pushErrorScope('internal');
            device.pushErrorScope('out-of-memory');
        }
        async function popScopes(rec) {
            var errors = [];
            for (var i = 0; i < 3; i++) {
                var e = await device.popErrorScope();
                if (e) errors.push(e.constructor.name + ': ' + e.message);
            }
            if (errors.length) rec.scopeErrors = errors;
            return errors;
        }
        function finishStage(rec) {
            rec.ms = ms(now() - stageStart);
        }

        async function module(src, name, key) {
            await begin(name);
            var rec = { bytes: src.length };
            r.stages[key] = rec;
            pushScopes();
            var t = now();
            var mod = device.createShaderModule({ code: src, label: spec.key + ' ' + key });
            rec.callMs = ms(now() - t);
            r.blockedMs += now() - t;
            var info = await limited(mod.getCompilationInfo());
            rec.infoMs = ms(now() - t);
            var errors = await popScopes(rec);
            var messages = info.messages || [];
            rec.messages = messages.length;
            rec.ok = !errors.length && !messages.some(function (m) { return m.type === 'error'; });
            rec.log = messages.map(function (m) {
                return m.type + ' at ' + m.lineNum + ':' + m.linePos + ': ' + m.message;
            }).concat(errors).join('\n');
            finishStage(rec);
            return mod;
        }

        /* The layout: every binding either stage declares, in groups 0 to
           3, each kind bound to its dummy. */
        function makeLayout() {
            var groups = [[], [], [], []];
            var seen = {};
            [[vsSrc, GPUShaderStage.VERTEX], [fsSrc, GPUShaderStage.FRAGMENT]].forEach(function (s) {
                wgslBindings(s[0]).forEach(function (b) {
                    var id = b.group + ':' + b.binding;
                    if (seen[id]) { seen[id].visibility |= s[1]; return; }
                    var entry = { binding: b.binding, visibility: s[1] };
                    if (b.kind === 'uniform') entry.buffer = { type: 'uniform' };
                    else if (b.kind === 'sampler') entry.sampler = { type: 'filtering' };
                    else if (b.kind === 'comparison') entry.sampler = { type: 'comparison' };
                    else if (b.kind === 'depth') entry.texture = { sampleType: 'depth' };
                    else entry.texture = { sampleType: 'float',
                                           viewDimension: b.kind === 'array' ? '2d-array' : '2d' };
                    entry.kind = b.kind;
                    seen[id] = entry;
                    groups[b.group].push(entry);
                });
            });
            var layouts = [], bindGroups = [];
            groups.forEach(function (entries) {
                var layout = device.createBindGroupLayout({ entries: entries.map(function (e) {
                    var c = Object.assign({}, e);
                    delete c.kind;
                    return c;
                }) });
                layouts.push(layout);
                bindGroups.push(device.createBindGroup({ layout: layout, entries: entries.map(function (e) {
                    return { binding: e.binding,
                             resource: e.kind === 'uniform' ? { buffer: env.dummies.buffer }
                                 : e.kind === 'sampler' ? env.dummies.sampler
                                 : e.kind === 'array' ? env.dummies.array : env.dummies.texture };
                }) }));
            });
            r.bindings = groups.map(function (g) {
                return g.map(function (e) { return e.binding + ' ' + e.kind; }).join(', ');
            });
            return { layout: device.createPipelineLayout({ bindGroupLayouts: layouts }),
                     bindGroups: bindGroups };
        }

        function vertexState(vsMod) {
            var inputs = wgslVertexInputs(vsSrc);
            var offset = 0, attributes = [];
            inputs.forEach(function (a) {
                var f = GPU_VERTEX_FORMATS[a.type];
                if (!f) throw new Error('no vertex format for ' + a.type);
                attributes.push({ shaderLocation: a.location, offset: offset, format: f[0] });
                offset += f[1];
            });
            return { state: { module: vsMod, entryPoint: 'main',
                              buffers: attributes.length ? [{ arrayStride: offset, attributes: attributes }] : [] },
                     stride: offset };
        }

        function pipelineDesc(vsMod, fsMod, layout, vertex, formats, depth) {
            var desc = {
                label: spec.key + ' ' + (formats.join('+') || 'depth only'),
                layout: layout,
                vertex: vertex.state,
                fragment: { module: fsMod, entryPoint: 'main',
                            targets: formats.map(function (f) {
                                var off = /:off$/.test(f);
                                return { format: GPU_FORMATS[f.replace(/:off$/, '')],
                                         writeMask: off ? 0 : GPUColorWrite.ALL };
                            }) },
                primitive: { topology: 'triangle-list', cullMode: 'none' },
                multisample: { count: 1 }
            };
            if (depth) {
                desc.depthStencil = { format: GPU_DEPTH, depthWriteEnabled: true,
                                      depthCompare: 'less-equal' };
            }
            return desc;
        }

        async function makePipeline(desc, rec) {
            pushScopes();
            var t = now();
            var pipeline = null;
            try {
                pipeline = await limited(device.createRenderPipelineAsync(desc));
            } catch (err) {
                if (err instanceof Stop) throw err;
                rec.log = (err.reason ? err.reason + ': ' : '') + err.message;
            }
            rec.pipelineMs = ms(now() - t);
            var errors = await popScopes(rec);
            if (errors.length) rec.log = (rec.log ? rec.log + '\n' : '') + errors.join('\n');
            rec.ok = !!pipeline && !errors.length;
            return pipeline;
        }

        async function drawWith(pipeline, bindGroups, vertex, formats, depth, rec) {
            var t0 = now();
            var textures = [], views = [];
            formats.forEach(function (f) {
                var tex = device.createTexture({ size: [SIZE, SIZE, 1],
                    format: GPU_FORMATS[f.replace(/:off$/, '')],
                    usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
                textures.push(tex);
                made.push(tex);
                views.push(tex.createView());
            });
            var depthTex = null;
            if (depth) {
                depthTex = device.createTexture({ size: [SIZE, SIZE, 1], format: GPU_DEPTH,
                                                  usage: GPUTextureUsage.RENDER_ATTACHMENT });
                made.push(depthTex);
            }
            var vbuf = null;
            if (vertex.stride) {
                vbuf = device.createBuffer({ size: vertex.stride * 3, usage: GPUBufferUsage.VERTEX });
                made.push(vbuf);
            }
            var read = null, readFormat = null;
            var firstOn = formats.findIndex(function (f) { return !/:off$/.test(f); });
            if (firstOn >= 0) {
                read = device.createBuffer({ size: 256,
                    usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ });
                made.push(read);
                readFormat = formats[firstOn];
            }
            pushScopes();
            var encoder = device.createCommandEncoder();
            var pass = encoder.beginRenderPass({
                colorAttachments: views.map(function (v) {
                    return { view: v, loadOp: 'clear', storeOp: 'store',
                             clearValue: { r: 0, g: 0, b: 0, a: 0 } };
                }),
                depthStencilAttachment: depthTex ? { view: depthTex.createView(), depthClearValue: 1,
                                                     depthLoadOp: 'clear', depthStoreOp: 'store' }
                                                 : undefined
            });
            pass.setPipeline(pipeline);
            bindGroups.forEach(function (g, i) { pass.setBindGroup(i, g); });
            if (vbuf) pass.setVertexBuffer(0, vbuf);
            pass.draw(3);
            pass.end();
            if (read) {
                encoder.copyTextureToBuffer({ texture: textures[firstOn] },
                                            { buffer: read, bytesPerRow: 256 }, [1, 1, 1]);
            }
            device.queue.submit([encoder.finish()]);
            var t1 = now();
            rec.submitMs = ms(t1 - t0);
            await limited(device.queue.onSubmittedWorkDone());
            var t2 = now();
            rec.gpuMs = ms(t2 - t1);
            if (read) {
                await limited(read.mapAsync(GPUMapMode.READ));
                var bytes = new Uint8Array(read.getMappedRange().slice(0));
                read.unmap();
                var f = readFormat.replace(/:off$/, '');
                var px = f === 'rgba8' ? Array.prototype.map.call(bytes.slice(0, 4), function (v) { return v / 255; })
                    : f === 'rgba16f' ? Array.prototype.map.call(new Uint16Array(bytes.buffer, 0, 4), halfToFloat)
                    : [new Float32Array(bytes.buffer, 0, 1)[0]];
                rec.pixel = px.map(function (v) { return Math.round(v * 1000) / 1000; });
                rec.readMs = ms(now() - t2);
            }
            var errors = await popScopes(rec);
            rec.ok = !errors.length;
            if (errors.length) rec.log = errors.join('\n');
            rec.target = formats.join('+') + (depth ? '+depth' : '');
        }

        try {
            var vsMod = await module(vsSrc, 'compiling vertex shader module', 'vertex');
            var fsMod = await module(fsSrc, 'compiling fragment shader module', 'fragment');
            if (!r.stages.vertex.ok || !r.stages.fragment.ok) {
                r.outcome = (r.stages.vertex.ok ? 'fragment' : 'vertex') + ' module failed';
            } else {
                await begin('making the pipeline');
                var lrec = {};
                r.stages.link = lrec;
                var lay = makeLayout();
                var vertex = vertexState(vsMod);
                var pipeline = await makePipeline(
                    pipelineDesc(vsMod, fsMod, lay.layout, vertex, spec.targets, spec.depth), lrec);
                finishStage(lrec);
                if (!pipeline) {
                    r.outcome = 'pipeline failed';
                } else {
                    await begin('first draw');
                    var drec = {};
                    r.stages.draw = drec;
                    await drawWith(pipeline, lay.bindGroups, vertex, spec.targets, spec.depth, drec);
                    finishStage(drec);
                    r.variants = [];
                    for (var v = 0; v < spec.variants.length; v++) {
                        var formats = spec.variants[v];
                        var label = formats.length ? formats.join('+') : 'depth only';
                        await begin('pipeline and draw into ' + label);
                        var out = { target: label };
                        r.variants.push(out);
                        var vp = await makePipeline(
                            pipelineDesc(vsMod, fsMod, lay.layout, vertex, formats, spec.depth), out);
                        if (vp) {
                            var d = {};
                            await drawWith(vp, lay.bindGroups, vertex, formats, spec.depth, d);
                            out.drawMs = ms((d.submitMs || 0) + (d.gpuMs || 0) + (d.readMs || 0));
                            out.pixel = d.pixel;
                            if (!d.ok) out.log = d.log;
                        } else {
                            out.error = out.log || 'pipeline failed';
                        }
                        finishStage(out);
                    }
                    var bad = [drec].concat(r.variants).filter(function (x) { return x.ok === false || x.error; });
                    r.outcome = bad.length ? 'errors in a draw (see log)' : 'ok';
                }
            }
        } catch (err) {
            if (err instanceof Stop) {
                var secs = Math.round(err.after / 1000);
                if (err.kind === 'timeout') {
                    r.outcome = 'timed out in ' + err.stage + ' after ' + secs + ' s';
                    r.timedOut = true;
                } else {
                    r.outcome = 'device lost in ' + err.stage + ' after ' + secs + ' s: ' + env.lostInfo;
                    r.contextLost = true;
                }
                /* Error scopes may be left open and the device busy: the
                   next program gets a new device. */
                r.restart = true;
            } else {
                r.outcome = 'error in ' + stage + ': ' + String(err && err.stack || err);
                r.restart = true;
            }
        }
        if (env.uncaptured.length) {
            r.notes.push('uncaptured errors: ' + env.uncaptured.join(' | '));
            env.uncaptured = [];
        }
        r.totalMs = ms(now() - tStart);
        r.blockedMs = ms(r.blockedMs);
        delete r.stage;
        if (!r.restart) made.forEach(function (o) { o.destroy(); });
        return r;
    }

    async function makeApiEnv(api, opts, thread) {
        if (api === 'webgpu') return makeGpuEnv(opts, thread);
        var canvas = thread === 'worker' ? new OffscreenCanvas(SIZE, SIZE) : document.createElement('canvas');
        canvas.width = SIZE;
        canvas.height = SIZE;
        var env = makeEnv(canvas, opts, thread);
        return env || { error: 'WebGL2 is not available' +
                        (thread === 'worker' ? ' on an OffscreenCanvas in a worker' : '') };
    }

    function runApiProgram(env, spec, shaders, hooks) {
        return env.api === 'webgpu' ? runGpuProgram(env, spec, shaders, hooks)
                                    : runProgram(env, spec, shaders, hooks);
    }

    /* ---- In the worker ---- */
    if (IN_WORKER) {
        var wEnv = null, wShaders = null;
        self.onmessage = function (e) {
            var m = e.data;
            if (m.cmd === 'init') {
                wShaders = m.shaders;
                makeApiEnv(m.api, m.opts, 'worker').then(function (env) {
                    if (env.error) {
                        self.postMessage({ type: 'error', error: env.error });
                    } else {
                        wEnv = env;
                        self.postMessage({ type: 'ready', context: wEnv.info });
                    }
                }, function (err) {
                    self.postMessage({ type: 'error', error: String(err && err.message || err) });
                });
            } else if (m.cmd === 'program') {
                runApiProgram(wEnv, specFor(m.key), wShaders, {
                    stage: function (name, partial) {
                        self.postMessage({ type: 'stage', stage: name,
                                           partial: JSON.parse(JSON.stringify(partial)) });
                    }
                }).then(function (result) {
                    self.postMessage({ type: 'done', result: result });
                });
            }
        };
        return;
    }

    /* ---- On the page ---- */

    function readOptions(query) {
        var q = new URLSearchParams(query);
        var limit = parseFloat(q.get('limit'));
        var only = (q.get('only') || '').split(',').map(function (s) { return s.trim(); })
            .filter(function (s) { return s; });
        var api = q.get('api') || 'both';
        var apis = api === 'webgpu' ? ['webgpu'] : api === 'webgl2' ? ['webgl2'] : ['webgl2', 'webgpu'];
        return { limitMs: (limit > 0 ? limit : 120) * 1000, only: only, apis: apis,
                 nopar: q.get('nopar') === '1', noWorker: q.get('worker') === '0',
                 strict: q.get('strict') === '1' };
    }

    /* Lets the page draw: a frame where frames are drawn, a moment where
       they are not (a tab in the background). */
    function paint() {
        return new Promise(function (resolve) {
            var done = false;
            function go() { if (!done) { done = true; setTimeout(resolve, 0); } }
            if (typeof requestAnimationFrame === 'function') requestAnimationFrame(go);
            setTimeout(go, 100);
        });
    }

    /* Runs programs in a worker. A stage that goes past the limit without
       the worker answering (a call that does not return) stops the worker;
       the next program gets a new one. */
    function workerRunner(api, shaders, opts, onStage) {
        var source = '(' + webshaderMain.toString() + ')();';
        var url = URL.createObjectURL(new Blob([source], { type: 'text/javascript' }));
        var worker = null;
        var self_ = { thread: 'worker' };
        var what = api === 'webgpu' ? 'a WebGPU device' : 'a WebGL2 context';
        self_.spawn = function () {
            return new Promise(function (resolve, reject) {
                var settled = false;
                try {
                    worker = new Worker(url);
                } catch (err) {
                    reject(err);
                    return;
                }
                var timer = setTimeout(function () {
                    if (settled) return;
                    settled = true;
                    worker.terminate();
                    reject(new Error('the worker did not make ' + what + ' in time'));
                }, Math.max(opts.limitMs, 30000));
                worker.onmessage = function (e) {
                    if (settled) return;
                    settled = true;
                    clearTimeout(timer);
                    if (e.data.type === 'ready') resolve(e.data.context);
                    else reject(new Error(e.data.error));
                };
                worker.onerror = function (e) {
                    if (settled) return;
                    settled = true;
                    clearTimeout(timer);
                    reject(new Error('worker failed: ' + (e.message || 'unknown')));
                };
                worker.postMessage({ cmd: 'init', api: api, shaders: shaders,
                                     opts: { limitMs: opts.limitMs, nopar: opts.nopar,
                                             strict: opts.strict } });
            });
        };
        self_.program = function (spec) {
            return new Promise(function (resolve) {
                var stage = 'starting', stageStart = now(), partial = null, tProgram = now();
                var watch = setInterval(function () {
                    /* The worker stops a wait itself at the limit; this is
                       for a call inside it that does not return. */
                    if (now() - stageStart > opts.limitMs + Math.min(5000, opts.limitMs)) {
                        clearInterval(watch);
                        worker.terminate();
                        worker = null;
                        var r = partial || { key: spec.key, name: spec.name, vs: spec.vs, fs: spec.fs,
                                             stages: {}, notes: [] };
                        r.outcome = 'timed out in ' + stage + ' after ' +
                            Math.round((now() - stageStart) / 1000) + ' s';
                        r.timedOut = true;
                        r.workerStopped = true;
                        r.totalMs = ms(now() - tProgram);
                        r.blockedMs = ms(r.blockedMs || 0);
                        r.notes = (r.notes || []).concat(['the call did not return; the worker was stopped']);
                        delete r.stage;
                        resolve(r);
                    }
                }, 500);
                worker.onmessage = function (e) {
                    var m = e.data;
                    if (m.type === 'stage') {
                        stage = m.stage;
                        stageStart = now();
                        partial = m.partial;
                        onStage(spec, m.stage);
                    } else if (m.type === 'done') {
                        clearInterval(watch);
                        resolve(m.result);
                    }
                };
                worker.onerror = function (e) {
                    clearInterval(watch);
                    var r = partial || { key: spec.key, name: spec.name, stages: {}, notes: [] };
                    r.outcome = 'error in ' + stage + ': worker failed: ' + (e.message || 'unknown');
                    r.workerStopped = true;
                    resolve(r);
                };
                worker.postMessage({ cmd: 'program', key: spec.key });
            });
        };
        self_.restart = function () {
            if (worker) worker.terminate();
            worker = null;
            return self_.spawn();
        };
        self_.close = function () {
            if (worker) worker.terminate();
            worker = null;
            URL.revokeObjectURL(url);
        };
        return self_;
    }

    /* Runs programs on the page itself. */
    function pageRunner(api, shaders, opts, onStage) {
        var env = null;
        var self_ = { thread: 'page' };
        self_.spawn = async function () {
            var made = await makeApiEnv(api, opts, 'page');
            if (made.error) throw new Error(made.error);
            env = made;
            return env.info;
        };
        self_.program = function (spec) {
            return runApiProgram(env, spec, shaders, {
                stage: function (name) {
                    onStage(spec, name);
                    return paint();
                }
            });
        };
        self_.close = function () {
            if (!env) return;
            if (env.device) {
                env.device.destroy();
            } else {
                var lose = env.gl.getExtension('WEBGL_lose_context');
                if (lose) lose.loseContext();
            }
            env = null;
        };
        self_.restart = function () {
            self_.close();
            return self_.spawn();
        };
        return self_;
    }

    function outcomeShort(p) {
        return p.outcome || (p.skipped ? 'skipped: ' + p.skipped : '-');
    }

    var API_NAMES = { webgl2: 'WebGL2', webgpu: 'WebGPU' };

    /* One API's verdict. */
    function verdict(a) {
        var name = API_NAMES[a.api] + ': ';
        if (a.error && !a.runs.length) return name + 'FAILED: ' + a.error;
        var first = a.runs[0] ? a.runs[0].programs : [];
        var bad = first.filter(function (p) { return p.outcome !== 'ok'; });
        var head = a.finished ? '' : 'PARTIAL (still running): ';
        if (!a.runs.length && !a.finished) return name + 'waiting';
        if (!first.length) return name + head + 'nothing finished yet';
        return name + head + (bad.length === 0
            ? 'ALL ' + first.length + ' PROGRAMS BUILT AND DREW'
            : bad.length + ' OF ' + first.length + ' PROGRAMS DID NOT FINISH: ' +
              bad.map(function (p) { return p.name + ' (' + outcomeShort(p) + ')'; }).join(', '));
    }

    function verdicts(result) {
        return result.apis.map(verdict).join(' / ');
    }

    function stageMs(p, key) {
        var s = p.stages && p.stages[key];
        return s && s.ms !== undefined ? s.ms : '-';
    }

    function variantText(v) {
        return v.target + ' ' + (v.ms !== undefined ? v.ms : '-') +
            (v.pipelineMs !== undefined ? ' (pipeline ' + v.pipelineMs + ')' : '') +
            (v.glError ? ' GL error ' + v.glError : '') + (v.error ? ' ' + v.error : '');
    }

    function contextLines(a, L) {
        var c = a.context;
        if (!c) return;
        if (a.api === 'webgpu') {
            L.push('Adapter: ' + JSON.stringify(c.adapter));
            if (c.missing && c.missing.length) L.push('MISSING LIMITS: ' + c.missing.join(', '));
            else L.push('Limits needed by the 3D view: all present');
            L.push('Features: ' + c.features.join(' '));
            if (c.wgslLanguageFeatures) L.push('WGSL language features: ' + c.wgslLanguageFeatures.join(' '));
            L.push('Limits: ' + Object.keys(c.limits).map(function (k) {
                return k + '=' + c.limits[k];
            }).join(' '));
            return;
        }
        L.push('Renderer: ' + (c.unmaskedRenderer || c.renderer) +
               ' | vendor: ' + (c.unmaskedVendor || c.vendor));
        L.push('Version: ' + c.version + ' | ' + c.glslVersion);
        L.push('Limits: ' + Object.keys(c.limits).map(function (k) {
            return k.replace(/^MAX_/, '') + '=' + c.limits[k];
        }).join(' '));
        L.push('Extensions: ' + Object.keys(c.extensions).map(function (k) {
            return k + '=' + (c.extensions[k] ? 'yes' : 'no');
        }).join(' '));
    }

    var STAGE_FIELDS = ['callMs', 'infoMs', 'messages', 'pollMs', 'waitMs', 'polls', 'statusMs',
                        'pipelineMs', 'setupMs', 'drawMs', 'readPixelsMs', 'submitMs', 'gpuMs', 'readMs'];

    function asText(result) {
        var L = [];
        L.push('WinBolo 3D view shader test (' + result.options.apis.map(function (k) {
            return API_NAMES[k];
        }).join(' and ') + ')');
        L.push('Result: ' + verdicts(result));
        L.push('When: ' + result.when + '   Page: ' + result.page);
        L.push('Options: limit ' + result.options.limitMs / 1000 + ' s per stage, ' +
               (result.options.only.length ? 'only ' + result.options.only.join(',') : 'all programs') +
               ', parallel extension ' + (result.options.nopar ? 'not used (nopar=1)' : 'used if present') +
               (result.options.strict ? ', WGSL uniformity checks on (strict=1)' : ''));
        L.push('User agent: ' + navigator.userAgent);
        result.notes.forEach(function (n) { L.push('NOTE: ' + n); });
        result.apis.forEach(function (a) {
            L.push('');
            L.push('==== ' + verdict(a));
            L.push('Run on the ' + (a.thread || '?'));
            contextLines(a, L);
            a.notes.forEach(function (n) { L.push('NOTE: ' + n); });
            var gpu = a.api === 'webgpu';
            a.runs.forEach(function (run) {
                L.push('');
                L.push('Run ' + run.run + (run.run > 1 ? ' (same page again)' : ' (first)') +
                       (run.wallMs !== undefined ? ', wall ' + run.wallMs + ' ms' : ', in progress'));
                L.push('program | outcome | vs bytes | fs bytes | ' +
                       (gpu ? 'vertex module | fragment module | pipeline' : 'vertex compile | fragment compile | link') +
                       ' | first draw | total | thread held | other targets   (ms)');
                run.programs.forEach(function (p) {
                    L.push([p.name, outcomeShort(p), p.vsBytes, p.fsBytes,
                            stageMs(p, 'vertex'), stageMs(p, 'fragment'), stageMs(p, 'link'),
                            stageMs(p, 'draw'), p.totalMs, p.blockedMs,
                            (p.variants || []).map(variantText).join('; ')].join(' | '));
                    ['vertex', 'fragment', 'link', 'draw'].forEach(function (k) {
                        var s = p.stages && p.stages[k];
                        if (!s) return;
                        var parts = [];
                        STAGE_FIELDS.forEach(function (f) {
                            if (s[f] !== undefined) parts.push(f.replace(/Ms$/, '') + ' ' + s[f]);
                        });
                        if (s.target) parts.push('into ' + s.target + ' pixel ' + JSON.stringify(s.pixel));
                        if (s.glError) parts.push('GL error ' + s.glError);
                        L.push('  ' + k + ': ' + parts.join(', '));
                        if (s.log) L.push('  ' + k + ' log:\n' + s.log);
                    });
                    (p.variants || []).forEach(function (v) {
                        if (v.log) L.push('  ' + v.target + ' log:\n' + v.log);
                    });
                    if (p.notes && p.notes.length) L.push('  notes: ' + p.notes.join('; '));
                });
            });
        });
        L.push('');
        L.push('WEBSHADER_RESULT ' + JSON.stringify(result));
        return L.join('\n');
    }

    function el(tag, text, style) {
        var e = document.createElement(tag);
        if (text !== undefined) e.textContent = text;
        if (style) e.setAttribute('style', style);
        return e;
    }

    function makeUi(root) {
        root.textContent = '';
        var ui = {};
        ui.verdict = el('div', 'Starting…', 'font-weight:bold;font-size:16px;margin:0 0 4px 0');
        ui.clock = el('div', '', 'font:14px monospace;margin:0 0 4px 0;color:#035');
        ui.info = el('div', '', 'margin:0 0 6px 0');
        ui.tables = el('div');
        ui.button = el('button', 'Copy results (partial)', 'margin:8px 0 4px 0;font-size:14px;padding:4px 12px');
        ui.text = el('textarea', undefined, 'width:100%;height:220px;font:11px monospace');
        ui.text.readOnly = true;
        [ui.verdict, ui.clock, ui.info, ui.tables, ui.button, ui.text].forEach(function (e) {
            root.appendChild(e);
        });
        return ui;
    }

    function apiInfo(a) {
        var c = a.context;
        if (!c) return API_NAMES[a.api] + ': ' + (a.error || 'starting');
        if (a.api === 'webgpu') {
            return 'WebGPU: ' + [c.adapter.vendor, c.adapter.architecture, c.adapter.description,
                                 c.adapter.backendType].filter(function (x) { return x; }).join(' / ') +
                (c.adapter.isFallbackAdapter ? ' (FALLBACK ADAPTER)' : '') +
                ' | run on the ' + (a.thread || '?') +
                (c.missing && c.missing.length ? ' | MISSING LIMITS: ' + c.missing.join(', ') : '');
        }
        return 'WebGL2: ' + (c.unmaskedRenderer || c.renderer) + ' | run on the ' + (a.thread || '?') +
            ' | parallel extension: ' + (a.options.nopar ? 'not used'
                : (c.extensions.KHR_parallel_shader_compile ? 'yes' : 'no'));
    }

    function render(ui, result) {
        ui.verdict.textContent = verdicts(result);
        ui.info.textContent = '';
        result.apis.forEach(function (a) { ui.info.appendChild(el('div', apiInfo(a))); });
        ui.info.appendChild(el('div', 'limit ' + result.options.limitMs / 1000 + ' s per stage' +
            (result.notes.length ? ' | NOTE: ' + result.notes.join(' ') : '')));
        ui.tables.textContent = '';
        result.apis.forEach(function (a) {
            var gpu = a.api === 'webgpu';
            a.runs.forEach(function (run) {
                ui.tables.appendChild(el('div', API_NAMES[a.api] + ', run ' + run.run +
                    (run.run > 1 ? ' (same page again)' : ' (first)') +
                    (run.wallMs !== undefined ? ' — wall ' + run.wallMs + ' ms' : ' — in progress'),
                    'margin:8px 0 2px 0;font-weight:bold'));
                var table = el('table', undefined, 'border-collapse:collapse;font:12px monospace');
                var head = ['program', 'outcome', 'vs KB', 'fs KB',
                            gpu ? 'vertex module' : 'vertex compile',
                            gpu ? 'fragment module' : 'fragment compile',
                            gpu ? 'pipeline' : 'link', 'first draw', 'total ms', 'thread held ms',
                            'other targets ms'];
                var tr = el('tr');
                head.forEach(function (h) {
                    tr.appendChild(el('th', h, 'border:1px solid #888;padding:2px 5px;text-align:left'));
                });
                table.appendChild(tr);
                run.programs.forEach(function (p) {
                    var cells = [p.name, outcomeShort(p),
                                 p.vsBytes ? Math.round(p.vsBytes / 1024) : '-',
                                 p.fsBytes ? Math.round(p.fsBytes / 1024) : '-',
                                 stageMs(p, 'vertex'), stageMs(p, 'fragment'), stageMs(p, 'link'),
                                 stageMs(p, 'draw'), p.totalMs, p.blockedMs,
                                 (p.variants || []).map(variantText).join(', ')];
                    var row = el('tr');
                    cells.forEach(function (v, i) {
                        var bad = i === 1 && v !== 'ok';
                        row.appendChild(el('td', v === undefined ? '-' : String(v),
                            'border:1px solid #888;padding:2px 5px' + (bad ? ';color:#c00;font-weight:bold' : '')));
                    });
                    table.appendChild(row);
                });
                ui.tables.appendChild(table);
            });
        });
        ui.text.value = asText(result);
        ui.button.textContent = result.finished ? 'Copy results' : 'Copy results (partial)';
    }

    /* Runs every program, twice, with one API, into a.runs. */
    async function runApi(a, shaders, specs, opts, hooks) {
        var api = a.api;
        var what = api === 'webgpu' ? 'a WebGPU device' : 'a WebGL2 context';
        var runner = null;
        var canWorker = typeof Worker !== 'undefined' &&
            (api === 'webgpu' || typeof OffscreenCanvas !== 'undefined');
        hooks.current('making ' + what);
        if (!opts.noWorker && canWorker) {
            runner = workerRunner(api, shaders, opts, hooks.onStage);
            try {
                a.context = await runner.spawn();
            } catch (err) {
                a.notes.push('could not run in a worker (' + err.message + '), ran on the page');
                runner.close();
                runner = null;
            }
        }
        if (!runner) {
            runner = pageRunner(api, shaders, opts, hooks.onStage);
            try {
                a.context = await runner.spawn();
            } catch (err) {
                a.error = err.message;
            }
        }
        a.thread = runner.thread;
        hooks.log(API_NAMES[api] + ' on the ' + a.thread + ': ' + (a.context
            ? (api === 'webgpu' ? JSON.stringify(a.context.adapter)
                                : (a.context.unmaskedRenderer || a.context.renderer))
            : a.error));
        hooks.render();
        if (a.context) {
            var failedFirst = {};
            for (var run = 1; run <= 2; run++) {
                var runResult = { run: run, programs: [] };
                a.runs.push(runResult);
                var tRun = now();
                for (var i = 0; i < specs.length; i++) {
                    var spec = specs[i];
                    if (failedFirst[spec.key]) {
                        runResult.programs.push({ key: spec.key, name: spec.name,
                                                  skipped: failedFirst[spec.key] });
                        continue;
                    }
                    if (!shaders[spec.vs] || !shaders[spec.fs]) {
                        runResult.programs.push({ key: spec.key, name: spec.name,
                                                  skipped: 'no source on this page' });
                        continue;
                    }
                    hooks.current(API_NAMES[api] + ' ' + spec.name + ': starting');
                    var p = await runner.program(spec);
                    runResult.programs.push(p);
                    hooks.log(API_NAMES[api] + ' run ' + run + ' ' + spec.name + ': ' + p.outcome +
                              ' (' + p.totalMs + ' ms)');
                    if (p.timedOut || p.contextLost || p.workerStopped) {
                        failedFirst[spec.key] = p.outcome + ' in run ' + run;
                        if (a.notes.indexOf(TIMEOUT_NOTE) < 0) a.notes.push(TIMEOUT_NOTE);
                    }
                    /* A wait the worker gave up on leaves a WebGL2 context
                       usable; a worker stopped in a call, a lost context or
                       a WebGPU device left mid-stage needs a new one, which
                       a browser still busy with the abandoned work may be
                       slow to give. */
                    if (p.contextLost || p.workerStopped || p.restart) {
                        for (var attempt = 1; attempt <= 2; attempt++) {
                            hooks.current('making ' + what + ' again (try ' + attempt + ')');
                            hooks.log('making ' + what + ' again (try ' + attempt + ')');
                            try {
                                await runner.restart();
                                break;
                            } catch (err) {
                                if (attempt === 2) {
                                    a.error = 'no new ' + what + ' after ' + spec.name + ': ' + err.message;
                                }
                            }
                        }
                    }
                    hooks.render();
                    if (a.error) break;
                }
                runResult.wallMs = ms(now() - tRun);
                if (a.error) break;
            }
        }
        runner.close();
        a.finished = true;
    }

    async function start(shaders, root, overrides) {
        /* The game page passes the query it was opened with, since the game
           changes the address once it starts. */
        var opts = readOptions(overrides && overrides.query !== undefined
                               ? overrides.query : location.search);
        var result = { test: 'webshader', when: new Date().toISOString(),
                       page: location.href.split('?')[0], options: opts, sources: {},
                       apis: [], notes: [], finished: false };
        /* GLSL from the caller; GLSL and WGSL of every shader and the test's
           own smaller builds from webshader_wgsl.js where the page has it. */
        var merged = {};
        Object.keys(shaders).forEach(function (k) {
            merged[k] = { stage: shaders[k].stage, source: shaders[k].source };
        });
        var extra = (typeof self !== 'undefined' && self.WEBSHADER_WGSL) || null;
        if (extra) {
            Object.keys(extra).forEach(function (k) {
                var e = extra[k];
                if (e.sameAs) {
                    result.notes.push(k + ' (' + e.defines.join(' ') + ') has the same SPIR-V as ' +
                                      e.sameAs + ', so it is not run on its own');
                    return;
                }
                merged[k] = merged[k] || { stage: e.stage };
                if (!merged[k].source) merged[k].source = e.glsl;
                else if (merged[k].source !== e.glsl) {
                    result.notes.push(k + ': the GLSL in webshader_wgsl.js differs from the page\'s; the page\'s is used');
                }
                merged[k].wgsl = e.wgsl;
                merged[k].defines = e.defines;
            });
        } else if (opts.apis.indexOf('webgpu') >= 0) {
            result.notes.push('webshader_wgsl.js is not loaded: no WGSL and none of the smaller builds');
        }
        shaders = merged;
        if (shaders.kScene3dVert) {
            shaders.kScene3dVertOnlyFrag = { stage: 'fragment',
                                             source: trivialFragmentFor(shaders.kScene3dVert.source) };
            if (shaders.kScene3dVert.wgsl) {
                shaders.kScene3dVertOnlyFrag.wgsl = trivialWgslFragmentFor(shaders.kScene3dVert.wgsl);
            }
        }
        Object.keys(shaders).forEach(function (k) {
            result.sources[k] = { stage: shaders[k].stage, bytes: (shaders[k].source || '').length,
                                  lines: (shaders[k].source || '').split('\n').length - 1,
                                  wgslBytes: shaders[k].wgsl ? shaders[k].wgsl.length : undefined,
                                  wgslLines: shaders[k].wgsl ? shaders[k].wgsl.split('\n').length - 1 : undefined,
                                  defines: shaders[k].defines };
        });
        var specs = PROGRAMS.filter(function (s) {
            return !opts.only.length || opts.only.indexOf(s.key) >= 0;
        });
        opts.only.forEach(function (k) {
            if (!specFor(k)) result.notes.push('only=' + k + ' names no program (' +
                PROGRAMS.map(function (s) { return s.key; }).join(', ') + ')');
        });
        var ui = makeUi(root);
        ui.button.addEventListener('click', function () {
            var text = asText(result);
            function fallback() {
                ui.text.value = text;
                ui.text.focus();
                ui.text.select();
                try { document.execCommand('copy'); ui.button.textContent = 'Copied'; }
                catch (e) { ui.button.textContent = 'Select the text and copy it by hand'; }
            }
            if (navigator.clipboard && navigator.clipboard.writeText) {
                navigator.clipboard.writeText(text).then(function () {
                    ui.button.textContent = 'Copied';
                }, fallback);
            } else {
                fallback();
            }
        });

        var current = { what: 'starting', since: now() };
        function log(text) {
            console.log('[webshader] ' + new Date().toISOString() + ' ' + text);
        }
        var hooks = {
            log: log,
            render: function () { render(ui, result); },
            current: function (what) {
                current = { what: what, since: now() };
                ui.clock.textContent = 'Now: ' + what + ', 0 s';
            },
            onStage: function (spec, stage) {
                var api = result.apis.length ? API_NAMES[result.apis[result.apis.length - 1].api] + ' ' : '';
                current = { what: api + spec.name + ': ' + stage, since: now() };
                log(current.what);
                ui.clock.textContent = 'Now: ' + current.what + ', 0 s';
            }
        };
        var clock = setInterval(function () {
            if (!current) return;
            ui.clock.textContent = 'Now: ' + current.what + ', ' +
                Math.floor((now() - current.since) / 1000) + ' s';
        }, 500);
        log('starting: apis ' + opts.apis.join(',') + ', limit ' + opts.limitMs / 1000 + ' s, only ' +
            (opts.only.join(',') || 'all') + ', nopar ' + opts.nopar + ', strict ' + opts.strict);
        render(ui, result);

        for (var i = 0; i < opts.apis.length; i++) {
            var a = { api: opts.apis[i], options: opts, runs: [], notes: [], finished: false };
            result.apis.push(a);
            try {
                await runApi(a, shaders, specs, opts, hooks);
            } catch (err) {
                a.error = 'test failed: ' + String(err && err.stack || err);
                a.finished = true;
            }
            render(ui, result);
        }
        clearInterval(clock);
        current = null;
        result.finished = true;
        ui.clock.textContent = 'Finished.';
        render(ui, result);
        console.log('WEBSHADER_RESULT ' + JSON.stringify(result));
        document.title = 'webshader: ' + verdicts(result);
        return result;
    }

    var TIMEOUT_NOTE = 'A stage timed out or the context or device was lost. The browser may ' +
        'still have been busy with the abandoned shader, which can slow the programs after it.';

    window.WebShaderTest = { start: start, programs: PROGRAMS, asText: asText };
}
webshaderMain();
