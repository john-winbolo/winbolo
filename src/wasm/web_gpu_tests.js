/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The page parameters of the web client's WebGPU test and developer modes,
   linked in with --pre-js only by a build with WINBOLO_WEB_GPU_TESTS
   (src/wasm/CMakeLists.txt). Runs at the start of winbolo.js, before the
   game starts and replaces the page's address. The bot pool's workers load
   the same script and have no document, so they skip it. */
if (typeof document !== 'undefined' && typeof window !== 'undefined') {
    /* ?gpu0=1: a WebGPU test triangle on a canvas under the game's,
       shown and hidden with F3; ?gpu0=shown starts with it shown
       (webgpu_triangle.c). Read now, as the game replaces the address
       once it starts. */
    Module.wbGpu0 = new URLSearchParams(window.location.search).get('gpu0') || '';

    /* ?gpu1=<scene>: test scenes drawn with SDL's GPU functions on
       WebGPU, on the same canvas (webgpu_test.c). */
    Module.wbGpu1 = new URLSearchParams(window.location.search).get('gpu1') || '';

    /* ?gpu3d=<what>: the 3D view's developer settings (web3d.c):
       pictures drawn by Scene3dShot, the view on from the first game, a
       quality or the classic tiles over the player's settings, and more
       of the view's lines on the console. Without it the 3D view is the
       player's to switch on with its key, as in any build. */
    Module.wbGpu3d = new URLSearchParams(window.location.search).get('gpu3d') || '';

    /* ?shadertest=1: compile the 3D view's shaders for WebGL2 on a
       canvas of the test's own (js/webshader.js, which webshader.html
       runs on its own too) and show the results in a panel over the
       page. Without the parameter none of it loads.
         - The panel goes on <html>, not <body>: when the game makes its
           window, SDL moves everything in <body> but the canvas into a
           hidden element (SDL_SetWindowFillDocument), and a panel there
           would vanish.
         - The test starts only once the game has shown its first screen
           (Module.wbScreen is set), so it cannot hold up the game's
           start, and it runs in a worker where the browser allows, so a
           slow compile does not stop the page.
         - The game replaces the address with the menu's once it starts,
           so a reload runs the game without the test: open the address
           with ?shadertest=1 again instead. */
    if (new URLSearchParams(window.location.search).get('shadertest')) {
        (function() {
            var box = document.createElement('div');
            box.setAttribute('style', 'position:fixed;top:0;left:0;right:0;' +
                'max-height:85vh;min-height:90px;overflow:auto;z-index:2147483647;' +
                'background:#fff;color:#111;font:13px sans-serif;padding:10px;' +
                'border-bottom:3px solid #c60;box-shadow:0 4px 16px rgba(0,0,0,.5)');
            var close = document.createElement('button');
            close.textContent = 'Close';
            close.setAttribute('style', 'float:right;font-size:14px');
            close.addEventListener('click', function() { box.remove(); });
            var title = document.createElement('div');
            title.textContent = 'WinBolo 3D view shader test';
            title.setAttribute('style', 'font-weight:bold;font-size:15px;margin-bottom:4px');
            var results = document.createElement('div');
            results.textContent = 'Waiting for the game to load…';
            box.appendChild(close);
            box.appendChild(title);
            box.appendChild(results);
            document.documentElement.appendChild(box);

            var script = document.createElement('script');
            script.src = '/js/webshader.js';
            document.head.appendChild(script);
            /* The WGSL and the smaller builds, for the WebGPU half. */
            var wgslScript = document.createElement('script');
            wgslScript.src = '/js/webshader_wgsl.js';
            document.head.appendChild(wgslScript);

            var query = window.location.search;
            var shaders = null;
            var gameRuntimeReady = Module.onRuntimeInitialized;
            Module.onRuntimeInitialized = function() {
                try {
                    gameRuntimeReady.apply(this, arguments);
                } finally {
                    try {
                        shaders = {};
                        var count = Module.ccall('wbWasmShaderTestCount', 'number', [], []);
                        for (var i = 0; i < count; i++) {
                            shaders[Module.ccall('wbWasmShaderTestName', 'string', ['number'], [i])] = {
                                stage: Module.ccall('wbWasmShaderTestStage', 'string', ['number'], [i]),
                                source: Module.ccall('wbWasmShaderTestSource', 'string', ['number'], [i])
                            };
                        }
                    } catch (err) {
                        results.textContent = 'Could not read the shaders from the game: ' + err;
                        shaders = null;
                    }
                    waitForGame(Date.now());
                }
            };
            function waitForGame(since) {
                if (!shaders) return;
                var shown = !!Module.wbScreen;
                var waited = Math.floor((Date.now() - since) / 1000);
                if (!(shown || waited >= 60) || !window.WebShaderTest) {
                    results.textContent = 'Waiting for the game to show its first screen, ' +
                        waited + ' s…';
                    setTimeout(function() { waitForGame(since); }, 500);
                    return;
                }
                /* A moment more for the game's first frames. */
                setTimeout(function() {
                    WebShaderTest.start(shaders, results, { query: query }).catch(function(err) {
                        results.textContent = 'Shader test stopped: ' + err;
                    });
                }, 2000);
            }
        })();
    }
}
