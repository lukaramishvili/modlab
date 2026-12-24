// ModLab browser simulator: Web MIDI output.
// Linked into modlab.js with --pre-js (see ../CMakeLists.txt). ModLabSim.cpp
// calls Module.modlabMidiSend(at, b0, b1, b2, length) for every MIDI message,
// with `at` already scheduled on the performance.now() clock (MidiSchedule.h).
//
// A small bar above the screen: "Enable MIDI" (the browser asks for
// permission), then a choice of output port, remembered in localStorage.
// Chrome, Edge and Firefox have Web MIDI; Safari does not.

(function () {
    var STORAGE_KEY = 'modlab.midiOutput';
    var access = null;
    var output = null;
    var bar, button, select, status;

    // Messages are scheduled up to ~20 ms ahead (MidiSchedule::LatencyMs), so
    // some may still be waiting in the browser: drop them where clear() exists,
    // and send All Notes Off now and again after anything still queued.
    var AFTER_QUEUE_MS = 30;

    function allNotesOff(port) {
        if (!port) return;
        try { if (port.clear) port.clear(); } catch (e) {}
        var later = performance.now() + AFTER_QUEUE_MS;
        for (var ch = 0; ch < 16; ++ch) {          // a MIDI page can pick any of the 16
            try {
                port.send([0xb0 | ch, 123, 0]);
                port.send([0xb0 | ch, 123, 0], later);
            } catch (e) {}
        }
    }

    function setOutput(id) {
        var next = null;
        if (access && id) {
            access.outputs.forEach(function (port) { if (port.id === id) next = port; });
        }
        if (output && output !== next) allNotesOff(output);
        output = next;
        try { localStorage.setItem(STORAGE_KEY, output ? output.id : ''); } catch (e) {}
        status.textContent = output ? 'sending (channels per MIDI page, PAGE + T4)' : '';
    }

    function fillPorts() {
        var wanted = output ? output.id : (localStorage.getItem(STORAGE_KEY) || '');
        select.innerHTML = '';
        var none = document.createElement('option');
        none.value = '';
        none.textContent = '(no output)';
        select.appendChild(none);
        var found = false;
        access.outputs.forEach(function (port) {
            var option = document.createElement('option');
            option.value = port.id;
            option.textContent = port.name;
            select.appendChild(option);
            if (port.id === wanted) found = true;
        });
        select.value = found ? wanted : '';
        select.style.display = '';
        button.style.display = 'none';
        if (output && !found) output = null;    // unplugged
        if (!output && found) setOutput(wanted);
        if (!found) status.textContent = '';
    }

    function enable() {
        navigator.requestMIDIAccess().then(function (midi) {
            access = midi;
            access.onstatechange = fillPorts;
            fillPorts();
        }, function (error) {
            status.textContent = 'MIDI access refused (' + (error && error.name || error) + ')';
        });
    }

    function buildBar() {
        bar = document.createElement('div');
        bar.id = 'modlab-midi';
        bar.style.cssText = 'font: 13px sans-serif; margin: 6px auto; text-align: center;';
        var label = document.createElement('span');
        label.textContent = 'MIDI out: ';
        button = document.createElement('button');
        button.textContent = 'Enable MIDI';
        select = document.createElement('select');
        select.style.display = 'none';
        status = document.createElement('span');
        status.style.cssText = 'margin-left: 8px; color: #888;';
        bar.appendChild(label);
        bar.appendChild(button);
        bar.appendChild(select);
        bar.appendChild(status);
        // published next to the manual (.github/workflows/modlab.yml): a way there
        if (/\/simulator\/$/.test(location.pathname)) {
            var manual = document.createElement('a');
            manual.href = '../';
            manual.textContent = 'Manual';
            manual.style.cssText = 'margin-left: 16px;';
            bar.appendChild(manual);
        }

        // keep keyboard focus off the controls: the simulator reads the keyboard
        button.onclick = function () { button.blur(); enable(); };
        select.onchange = function () { setOutput(select.value); select.blur(); };

        var canvas = document.getElementById('canvas');
        if (canvas && canvas.parentNode) canvas.parentNode.insertBefore(bar, canvas);
        else document.body.insertBefore(bar, document.body.firstChild);

        if (!navigator.requestMIDIAccess) {
            button.style.display = 'none';
            status.textContent = 'not supported in this browser';
            return;
        }
        // permission given on an earlier visit: connect without a click
        if (navigator.permissions && navigator.permissions.query) {
            navigator.permissions.query({ name: 'midi' }).then(function (result) {
                if (result.state === 'granted') enable();
            }, function () {});
        }
    }

    Module['modlabMidiSend'] = function (at, b0, b1, b2, length) {
        if (!output) return;
        var data = length >= 3 ? [b0, b1, b2] : length === 2 ? [b0, b1] : [b0];
        try { output.send(data, at); } catch (e) {}
    };

    window.addEventListener('pagehide', function () { allNotesOff(output); });

    if (typeof document !== 'undefined') {
        if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', buildBar);
        else buildBar();
    }
})();
