// Minimal client for Unreal Engine's "Python Remote Execution" protocol.
// Discovery: multicast UDP (239.0.0.1:6766). Commands: TCP back-channel.
// Reference: Engine/Plugins/Experimental/PythonScriptPlugin/Content/Python/remote_execution.py

import dgram from 'dgram';
import net from 'net';
import { randomUUID } from 'crypto';

const MULTICAST_GROUP = '239.0.0.1';
const MULTICAST_PORT = 6766;
const PROTOCOL_VERSION = 1;
const PROTOCOL_MAGIC = 'ue_py';

export class UeRemote {
  constructor() {
    this.nodeId = randomUUID();
    this.udp = null;
    this.tcpServer = null;
    this.tcpPort = 0;
    this.cmdSocket = null;
    this.cmdRemoteId = null;
    this.pending = null;
    this.instances = new Map();
    this.acceptResolver = null;
  }

  async start() {
    if (this.udp) return;
    await this._startTcp();
    await this._startUdp();
  }

  async _startTcp() {
    return new Promise((resolve, reject) => {
      const srv = net.createServer((sock) => {
        if (this.acceptResolver) {
          const r = this.acceptResolver;
          this.acceptResolver = null;
          r(sock);
        }
        sock.on('data', (chunk) => this._onTcpData(sock, chunk));
        sock.on('error', () => {});
        sock.on('close', () => {
          if (this.cmdSocket === sock) this.cmdSocket = null;
        });
      });
      srv.on('error', reject);
      srv.listen(0, '127.0.0.1', () => {
        this.tcpServer = srv;
        this.tcpPort = srv.address().port;
        resolve();
      });
    });
  }

  async _startUdp() {
    return new Promise((resolve, reject) => {
      const s = dgram.createSocket({ type: 'udp4', reuseAddr: true });
      s.on('error', reject);
      s.on('message', (msg, rinfo) => this._onUdp(msg, rinfo));
      s.bind(MULTICAST_PORT, () => {
        try {
          s.addMembership(MULTICAST_GROUP);
          s.setMulticastTTL(0);
          s.setMulticastLoopback(true);
          this.udp = s;
          resolve();
        } catch (e) {
          reject(e);
        }
      });
    });
  }

  stop() {
    try { this.udp?.close(); } catch {}
    this.udp = null;
    try { this.tcpServer?.close(); } catch {}
    this.tcpServer = null;
    try { this.cmdSocket?.destroy(); } catch {}
    this.cmdSocket = null;
    this.cmdRemoteId = null;
    this.pending = null;
    this.instances.clear();
  }

  _send(type, data, dest) {
    if (!this.udp) throw new Error('UeRemote not started');
    const env = {
      version: PROTOCOL_VERSION,
      magic: PROTOCOL_MAGIC,
      source: this.nodeId,
      type,
      data: data || {},
    };
    if (dest) env.dest = dest;
    this.udp.send(JSON.stringify(env), MULTICAST_PORT, MULTICAST_GROUP);
  }

  _onUdp(buf, rinfo) {
    let m;
    try { m = JSON.parse(buf.toString('utf8')); } catch { return; }
    if (m.magic !== PROTOCOL_MAGIC) return;
    if (m.source === this.nodeId) return;
    if (m.dest && m.dest !== this.nodeId) return;
    if (m.type === 'pong') {
      const d = m.data || {};
      this.instances.set(m.source, {
        nodeId: m.source,
        projectName: d.project_name || null,
        projectRoot: d.project_root || null,
        engineVersion: d.engine_version || null,
        machineName: d.machine_name || null,
        userName: d.user_name || null,
        address: rinfo.address,
        lastSeen: Date.now(),
      });
    }
  }

  _onTcpData(_sock, chunk) {
    if (!this.pending) return;
    this.pending.buffer = Buffer.concat([this.pending.buffer, chunk]);
    const text = this.pending.buffer.toString('utf8');
    try {
      const msg = JSON.parse(text);
      const p = this.pending;
      this.pending = null;
      clearTimeout(p.timer);
      if (msg.type === 'command_result') {
        p.resolve(msg.data || {});
      } else {
        p.reject(new Error(`Unexpected reply: ${msg.type}`));
      }
    } catch {
      /* incomplete JSON — wait for more data */
    }
  }

  async discover(timeoutMs = 1500) {
    if (!this.udp) await this.start();
    this.instances.clear();
    this._send('ping');
    await new Promise((r) => setTimeout(r, timeoutMs));
    return [...this.instances.values()];
  }

  async _ensureCmdSocket(remoteId) {
    if (this.cmdSocket && this.cmdRemoteId === remoteId) return;
    if (this.cmdSocket) {
      try { this.cmdSocket.destroy(); } catch {}
      this.cmdSocket = null;
    }
    const accepted = new Promise((resolve) => { this.acceptResolver = resolve; });
    this._send(
      'open_connection',
      { command_ip: '127.0.0.1', command_port: this.tcpPort },
      remoteId
    );
    const sock = await Promise.race([
      accepted,
      new Promise((_, reject) =>
        setTimeout(
          () => reject(new Error('UE did not connect — is Python Remote Execution enabled in Editor Preferences?')),
          5000
        )
      ),
    ]);
    this.cmdSocket = sock;
    this.cmdRemoteId = remoteId;
  }

  async runCommand(remoteId, command, { execMode = 'ExecuteFile', timeoutMs = 60000 } = {}) {
    if (this.pending) throw new Error('A command is already running');
    await this._ensureCmdSocket(remoteId);
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        if (this.pending) {
          this.pending = null;
          reject(new Error('Command timed out'));
        }
      }, timeoutMs);
      this.pending = { resolve, reject, timer, buffer: Buffer.alloc(0) };
      const env = {
        version: PROTOCOL_VERSION,
        magic: PROTOCOL_MAGIC,
        source: this.nodeId,
        type: 'command',
        dest: remoteId,
        data: { command, unattended: true, exec_mode: execMode },
      };
      this.cmdSocket.write(JSON.stringify(env), (err) => {
        if (err) {
          this.pending = null;
          reject(err);
        }
      });
    });
  }

  async closeConnection() {
    if (this.cmdRemoteId) this._send('close_connection', {}, this.cmdRemoteId);
    if (this.cmdSocket) {
      try { this.cmdSocket.destroy(); } catch {}
      this.cmdSocket = null;
    }
    this.cmdRemoteId = null;
  }
}

let singleton = null;
export function getRemote() {
  if (!singleton) singleton = new UeRemote();
  return singleton;
}
