(function ()
{
    "use strict";

    const steps = [
        7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,
        66,73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,
        337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,
        1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,
        4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
        15289,16818,18500,20350,22385,24623,27086,29794,32767
    ];
    const change = [-1,-1,-1,-1,2,4,6,8];

    function decode(bytes)
    {
        const pcm = new Float32Array(1280);
        let out = 0;
        for (let block = 0; block < 656; block += 164)
        {
            // The camera stores the state BEFORE encoding each 320-sample block.
            let predictor = (bytes[block] | bytes[block + 1] << 8) << 16 >> 16;
            let index = bytes[block + 2];
            if (index > 88 || bytes[block + 3] !== 0)
            {
                return null;
            }
            for (let i = 0; i < 320; ++i)
            {
                const nibble = (bytes[block + 4 + (i >> 1)] >> ((i & 1) * 4)) & 15;
                const step = steps[index];
                let delta = step >> 3;
                if (nibble & 1)
                {
                    delta += step >> 2;
                }
                if (nibble & 2)
                {
                    delta += step >> 1;
                }
                if (nibble & 4)
                {
                    delta += step;
                }
                predictor += (nibble & 8) ? -delta : delta;
                predictor = Math.max(-32768, Math.min(32767, predictor));
                index = Math.max(0, Math.min(88, index + change[nibble & 7]));
                pcm[out++] = predictor / 32768;
            }
        }
        return pcm;
    }

    function packets(emit)
    {
        let tail = new Uint8Array();
        return function (chunk)
        {
            const b = new Uint8Array(tail.length + chunk.length);
            b.set(tail);
            b.set(chunk, tail.length);
            let i = 0;
            // This firmware writes 31 bytes of ASF framing plus 656 bytes of media.
            while (i + 687 <= b.length)
            {
                if (b[i] !== 130 || b[i+1] || b[i+2] || b[i+3] !== 16 ||
                    b[i+4] !== 0x7d || b[i+22] !== 8)
                {
                    ++i;
                    continue;
                }
                if (b[i+13] === 129)
                {
                    i += 687;
                    continue;
                }
                if (b[i+13] === 130 && !b[i+5] && !b[i+6] &&
                    b[i+23] === 144 && b[i+24] === 2 && !b[i+25] && !b[i+26])
                {
                    const audio = decode(b.subarray(i+31, i+687));
                    if (audio)
                    {
                        emit(audio);
                        i += 687;
                        continue;
                    }
                }
                ++i;
            }
            tail = b.slice(i);
        };
    }

    const button = document.getElementById("audio_href");
    const status = document.getElementById("listenStatus");
    let current = null;
    let notice;

    function show(message)
    {
        clearTimeout(notice);
        status.textContent = message;
        status.style.padding = message ? "7px 12px" : "0";
        if (message)
        {
            notice = setTimeout(() => show(""), 4000);
        }
    }

    function stop(message)
    {
        const old = current;
        current = null;
        if (old)
        {
            clearTimeout(old.timer);
            old.abort.abort();
            old.context.close().catch(() => {});
        }
        button.setAttribute("aria-pressed", "false");
        button.className = "f11";
        button.parentElement.style.backgroundColor = "";
        show(message);
    }

    async function toggle()
    {
        if (current)
        {
            stop("Off");
            return;
        }
        let session;
        try
        {
            const Context = window.AudioContext || window.webkitAudioContext;
            if (!Context || !window.AbortController || !window.fetch)
            {
                stop("Browser unsupported");
                return;
            }
            const abort = new AbortController();
            const context = new Context();
            session = { context, abort };
            current = session;
            button.setAttribute("aria-pressed", "true");
            button.className = "f11_on";
            button.parentElement.style.backgroundColor = "#165557";
            show("Connecting…");
            function watchdog()
            {
                clearTimeout(session.timer);
                session.timer = setTimeout(() =>
                {
                    if (current === session)
                    {
                        stop("No audio received · retry");
                    }
                }, 12000);
            }
            watchdog();
            await context.resume();
            if (current !== session)
            {
                return;
            }
            const response = await fetch("videostream.asf",
            {
                credentials: "same-origin",
                cache: "no-store",
                signal: abort.signal
            });
            if (current !== session)
            {
                return;
            }
            if (!response.ok || !response.body || !response.body.getReader)
            {
                stop(response.ok ? "Streaming unavailable" : "Audio HTTP " + response.status);
                return;
            }
            const reader = response.body.getReader();
            let next = 0;
            const push = packets(samples =>
            {
                if (current !== session)
                {
                    return;
                }
                watchdog();
                const now = context.currentTime;
                if (next > now + 0.8)
                {
                    return;
                }
                const buffer = context.createBuffer(1, samples.length, 8000);
                buffer.getChannelData(0).set(samples);
                const source = context.createBufferSource();
                source.buffer = buffer;
                source.connect(context.destination);
                if (next < now + 0.005)
                {
                    next = now + 0.18;
                }
                source.start(next);
                next += buffer.duration;
                if (context.state !== "running")
                {
                    stop("Paused · retry");
                }
                else if (!session.started)
                {
                    session.started = true;
                    show("Listening");
                }
            });
            while (current === session)
            {
                const result = await reader.read();
                if (current !== session)
                {
                    return;
                }
                if (result.done)
                {
                    stop("Stream ended · retry");
                    return;
                }
                push(result.value);
            }
        }
        catch (error)
        {
            if (!session || current === session)
            {
                stop("Audio unavailable · retry");
            }
        }
    }

    button.addEventListener("click", event =>
    {
        event.preventDefault();
        toggle();
    });
    button.addEventListener("keydown", event =>
    {
        if (event.key === " ")
        {
            event.preventDefault();
            button.click();
        }
    });
    document.getElementById("content_frame").addEventListener("load", () =>
    {
        if (current && !document.getElementById("content_frame").contentDocument?.getElementById("imgDisplay"))
        {
            stop("");
        }
    });
    window.addEventListener("pagehide", () => stop(""));
    document.addEventListener("visibilitychange", () =>
    {
        if (document.hidden)
        {
            stop("Off");
        }
    });
})();
