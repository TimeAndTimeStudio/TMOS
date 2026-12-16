// Owner: Time And Time Studio

import path from 'node:path';
import { createHash } from 'node:crypto';

export const DISK_ACTION_SCRIPTS = {
  'reset-disk': 'tmfreset',
  'create-partition': 'tmfcreatepartition',
  'delete-partition': 'tmfdeletepartition',
  format: 'tmfformat',
  rename: 'tmfrename',
  mount: 'tmfmount',
  unmount: 'tmfunmount',
  'auto-mount-partition': 'tmfautomount',
};

export const DISK_ACTION_LABELS = {
  'reset-disk': 'TMF Reset Disk',
  'create-partition': 'TMF Create Partition',
  'delete-partition': 'TMF Delete Partition',
  format: 'TMF Format Partition',
  rename: 'TMF Rename Volume',
  mount: 'TMF Mount Volume',
  unmount: 'TMF Unmount Volume',
  'auto-mount-partition': 'TMF Configure Auto Mount',
};

function xml(value) {
  return value.replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;').replaceAll('"', '&quot;').replaceAll("'", '&apos;');
}

export function diskPolicyActions(roots) {
  return [...new Set(roots.map((root) => path.resolve(root)))].flatMap((root) => {
    const id = createHash('sha256').update(root).digest('hex').slice(0, 12);
    return Object.entries(DISK_ACTION_SCRIPTS).map(([action, name]) => `  <action id="studio.timeandtime.tmf.disks.bundle${id}.${name}">
    <description>${DISK_ACTION_LABELS[action]}</description>
    <message>Authentication is required for ${DISK_ACTION_LABELS[action]}</message>
    <defaults>
      <allow_any>no</allow_any>
      <allow_inactive>no</allow_inactive>
      <allow_active>auth_admin</allow_active>
    </defaults>
    <annotate key="org.freedesktop.policykit.exec.path">${xml(path.join(root, 'src', 'disk-actions', name))}</annotate>
  </action>`);
  });
}

export function createDiskPolicy(roots, previous = '') {
  const actions = diskPolicyActions(roots);
  const ids = new Set(actions.map((action) => action.match(/<action id="([^"]+)"/)[1]));
  // Keep registrations for other installed TMF bundles when updating this one.
  for (const match of previous.matchAll(/  <action id="(studio\.timeandtime\.tmf\.disks\.bundle[a-f0-9]{12}\.tmf[a-z]+)">[\s\S]*?  <\/action>/g)) {
    if (!ids.has(match[1])) { actions.push(match[0]); ids.add(match[1]); }
  }
  return `<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE policyconfig PUBLIC "-//freedesktop//DTD PolicyKit Policy Configuration 1.0//EN" "http://www.freedesktop.org/standards/PolicyKit/1/policyconfig.dtd">
<policyconfig>
  <vendor>Time And Time Studio</vendor>
  <icon_name>tmf</icon_name>
${actions.join('\n')}
</policyconfig>
`;
}
