// Just enough MQTT 3.1.1 over websockets to watch a room. Connect,
// subscribe, read publishes, keep alive. No library, so the page works
// on a LAN with no internet.

function encodeLength(n) {
    const out = [];
    do {
        let b = n % 128;
        n = Math.floor(n / 128);
        if (n > 0) b |= 0x80;
        out.push(b);
    } while (n > 0);
    return out;
}

function encodeString(s) {
    const bytes = new TextEncoder().encode(s);
    return [bytes.length >> 8, bytes.length & 0xff, ...bytes];
}

export class MqttWatcher {
    constructor(url, opts) {
        this.url = url;
        this.opts = opts || {};
        this.onEvents = () => {};
        this.onStatus = () => {};
        this.packetId = 1;
        this.buffer = new Uint8Array(0);
    }

    connect() {
        this.onStatus('connecting');
        this.ws = new WebSocket(this.url, 'mqtt');
        this.ws.binaryType = 'arraybuffer';

        this.ws.onopen = () => this.sendConnect();
        this.ws.onmessage = (m) => this.feed(new Uint8Array(m.data));
        this.ws.onclose = () => {
            this.onStatus('offline');
            clearInterval(this.pinger);
            setTimeout(() => this.connect(), 2000);
        };
        this.ws.onerror = () => this.onStatus('error');
    }

    send(bytes) {
        if (this.ws && this.ws.readyState === WebSocket.OPEN) {
            this.ws.send(new Uint8Array(bytes));
        }
    }

    sendConnect() {
        const id = this.opts.clientId || 'viewer-' + Math.random().toString(16).slice(2, 8);
        let flags = 0x02;                             // clean session
        const body = [...encodeString('MQTT'), 4, 0, 0, 60, ...encodeString(id)];

        if (this.opts.username) {
            flags |= 0x80;
            body.push(...encodeString(this.opts.username));
            if (this.opts.password) {
                flags |= 0x40;
                body.push(...encodeString(this.opts.password));
            }
        }
        body[7] = flags;                              // after the 6 byte name and level

        this.send([0x10, ...encodeLength(body.length), ...body]);
    }

    subscribe(filter) {
        const id = this.packetId++;
        const body = [id >> 8, id & 0xff, ...encodeString(filter), 1];
        this.send([0x82, ...encodeLength(body.length), ...body]);
    }

    feed(chunk) {
        const merged = new Uint8Array(this.buffer.length + chunk.length);
        merged.set(this.buffer);
        merged.set(chunk, this.buffer.length);
        this.buffer = merged;

        while (this.buffer.length >= 2) {
            let len = 0, mult = 1, at = 1;
            let byte;
            do {
                if (at >= this.buffer.length) return;  // length not all here yet
                byte = this.buffer[at++];
                len += (byte & 127) * mult;
                mult *= 128;
            } while (byte & 0x80);

            if (this.buffer.length < at + len) return; // body not all here yet

            this.handle(this.buffer[0], this.buffer.subarray(at, at + len));
            this.buffer = this.buffer.subarray(at + len);
        }
    }

    handle(header, body) {
        const type = header >> 4;

        if (type === 2) {                              // CONNACK
            if (body[1] !== 0) {
                this.onStatus('rejected ' + body[1]);
                return;
            }
            this.onStatus('online');
            this.subscribe(this.opts.topic);
            this.pinger = setInterval(() => this.send([0xc0, 0x00]), 30000);
            return;
        }

        if (type === 3) {                              // PUBLISH
            const qos = (header >> 1) & 3;
            const topicLen = (body[0] << 8) | body[1];
            let at = 2 + topicLen;

            let id = 0;
            if (qos > 0) {
                id = (body[at] << 8) | body[at + 1];
                at += 2;
                this.send([0x40, 0x02, id >> 8, id & 0xff]);   // PUBACK
            }
            this.onEvents(body.subarray(at));
        }
    }
}
