// TMSystem — Audit Logger
// Date: 2026-11-16

import fs from 'node:fs';
import path from 'node:path';

export function getClientIp(req, trustProxy = false) {
  if (trustProxy && req.headers['x-forwarded-for']) {
    const forwarded = req.headers['x-forwarded-for'].split(',')[0].trim();
    if (forwarded) return forwarded;
  }
  return req.socket?.remoteAddress || '';
}

export function createAuditLogger(config) {
  const auditFile = path.join(config.dataDir, 'audit.log');

  return {
    log(entry) {
      const record = {
        ts: new Date().toISOString(),
        ip: entry.ip || '',
        action: entry.action || '',
        target: entry.target || '',
        result: entry.result || 'ok',
        ...(entry.extra ? { extra: entry.extra } : {}),
      };

      const line = JSON.stringify(record) + '\n';
      // Asynchronous append without blocking request pipeline
      fs.appendFile(auditFile, line, { encoding: 'utf8', mode: 0o600 }, (err) => {
        if (err) {
          console.error('[TMSystem:AuditError] Failed to append to audit log:', err.message);
        }
      });
    },
  };
}
