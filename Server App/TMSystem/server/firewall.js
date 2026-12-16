// TMSystem — Firewall (firewalld public zone) manager
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { AppError } from './errors.js';

const execFileAsync = promisify(execFile);
const FIREWALL_CMD = '/usr/bin/firewall-cmd';
const ZONE = 'public';

const SERVICE_PORTS = {
  ssh: '22/tcp',
  http: '80/tcp',
  https: '443/tcp',
  dns: '53/tcp+udp',
  dhcpv6: '546/udp',
  'dhcpv6-client': '546/udp',
  cockpit: '9090/tcp',
  mdns: '5353/udp',
};

const KNOWN_LABELS = {
  '22/tcp': 'SSH',
  '8000/tcp': 'TMGit',
  '8005/tcp': 'TMSystem',
  '80/tcp': 'HTTP',
  '443/tcp': 'HTTPS',
};

async function runFirewall(args) {
  const isRoot = typeof process.getuid === 'function' && process.getuid() === 0;
  const cmd = isRoot ? FIREWALL_CMD : 'sudo';
  const cmdArgs = isRoot ? args : ['-n', FIREWALL_CMD, ...args];
  try {
    const { stdout } = await execFileAsync(cmd, cmdArgs, { timeout: 10000 });
    return (stdout || '').trim();
  } catch (err) {
    const detail = (err.stderr || err.stdout || err.message || '').trim();
    throw new AppError(500, 'FIREWALL_ERROR', `firewall-cmd failed: ${detail || 'permission denied or firewalld unavailable'}`);
  }
}

function validatePortSpec(portRaw, protoRaw) {
  const port = String(portRaw ?? '').trim();
  const proto = String(protoRaw ?? 'tcp').trim().toLowerCase();
  if (proto !== 'tcp' && proto !== 'udp') {
    throw new AppError(400, 'INVALID_PROTOCOL', 'Protocol must be tcp or udp');
  }
  const m = port.match(/^(\d+)(?:-(\d+))?$/);
  if (!m) {
    throw new AppError(400, 'INVALID_PORT', 'Port must be a number (1-65535) or range (e.g. 8000-8010)');
  }
  const start = Number(m[1]);
  const end = m[2] !== undefined ? Number(m[2]) : start;
  if (start < 1 || start > 65535 || end < 1 || end > 65535 || end < start) {
    throw new AppError(400, 'INVALID_PORT', 'Port must be between 1 and 65535');
  }
  return `${port}/${proto}`;
}

export async function listFirewall() {
  const [portsOut, servicesOut] = await Promise.all([
    runFirewall([`--zone=${ZONE}`, '--list-ports']),
    runFirewall([`--zone=${ZONE}`, '--list-services']),
  ]);

  const ports = portsOut ? portsOut.split(/\s+/).filter(Boolean) : [];
  const services = servicesOut ? servicesOut.split(/\s+/).filter(Boolean) : [];

  const rules = [];
  for (const svc of services) {
    const mappedPort = SERVICE_PORTS[svc] || '';
    rules.push({
      type: 'service',
      value: svc,
      port: mappedPort,
      label: svc.toUpperCase() + (mappedPort ? ` (${mappedPort})` : ''),
    });
  }
  for (const p of ports) {
    const label = KNOWN_LABELS[p] ? `${p} (${KNOWN_LABELS[p]})` : p;
    rules.push({
      type: 'port',
      value: p,
      port: p,
      label,
    });
  }

  return { zone: ZONE, rules };
}

export async function addFirewallPort(body) {
  const spec = validatePortSpec(body?.port, body?.protocol);
  await runFirewall([`--zone=${ZONE}`, `--add-port=${spec}`]);
  await runFirewall(['--permanent', `--zone=${ZONE}`, `--add-port=${spec}`]);
  return { added: spec, ...(await listFirewall()) };
}

export async function removeFirewallRule(body) {
  const type = String(body?.type ?? '').trim().toLowerCase();
  const value = String(body?.value ?? '').trim();
  if (type === 'port') {
    if (!/^\d+(-\d+)?\/(tcp|udp)$/.test(value)) {
      throw new AppError(400, 'INVALID_PORT', 'Invalid port specification');
    }
    await runFirewall([`--zone=${ZONE}`, `--remove-port=${value}`]);
    await runFirewall(['--permanent', `--zone=${ZONE}`, `--remove-port=${value}`]);
    return { removed: value, ...(await listFirewall()) };
  }
  if (type === 'service') {
    if (!/^[a-z0-9][a-z0-9_-]{0,63}$/.test(value)) {
      throw new AppError(400, 'INVALID_SERVICE', 'Invalid service name');
    }
    await runFirewall([`--zone=${ZONE}`, `--remove-service=${value}`]);
    await runFirewall(['--permanent', `--zone=${ZONE}`, `--remove-service=${value}`]);
    return { removed: value, ...(await listFirewall()) };
  }
  throw new AppError(400, 'INVALID_RULE', 'Rule type must be port or service');
}
