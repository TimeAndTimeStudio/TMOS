#!/usr/bin/env node
'use strict';

// Remove every user-reachable path to Chromium DevTools from TMB:
//   * the developer-tools accelerator table (F12, Ctrl+Shift+I/J/C, Ctrl+U)
//   * the IDC_DEV_TOOLS* commands handled by BrowserCommandController
//   * the "Inspect" item in the page context menu
//
// The DevTools frontend itself is not built (build_tmb.sh sets
// devtools_bundle = false) and tmb://inspect is already outside the WebUI
// allowlist. These edits close the remaining UI entry points.
const fs = require('node:fs');
const path = require('node:path');

const root = path.resolve(process.argv[2] || '');
if (!process.argv[2]) {
  console.error('Usage: tmb-remove-devtools.cjs CHROMIUM_SRC');
  process.exit(2);
}

function edit(relative, transform) {
  const name = path.join(root, relative);
  if (!fs.existsSync(name)) throw new Error('DevTools removal source not found: ' + name);
  const before = fs.readFileSync(name, 'utf8');
  const after = transform(before, relative);
  if (after !== before) fs.writeFileSync(name, after);
}

function replaceOnce(source, oldText, newText, relative, description, marker) {
  const count = source.split(oldText).length - 1;
  if (count === 0 && marker && source.includes(marker)) return source;
  if (count !== 1) {
    throw new Error('Expected one ' + description + ' in ' + relative + '; found ' + count);
  }
  return source.replace(oldText, newText);
}

// --- accelerator table -------------------------------------------------------
// The map itself stays declared so the file keeps its table shape; it is simply
// no longer registered. [[maybe_unused]] keeps -Wunused-const-variable quiet.
const accelerators = 'chrome/browser/ui/accelerator_table.cc';
edit(accelerators, (source, relative) => {
  const marker = '// TMB does not register developer tools accelerators.';
  if (!source.includes(marker)) {
    source = replaceOnce(
        source,
        '    accelerators->insert(accelerators->begin(),\n'
            + '                         std::begin(kDevToolsAcceleratorMap),\n'
            + '                         std::end(kDevToolsAcceleratorMap));\n',
        '    ' + marker + '\n', relative, 'DevTools accelerator registration');
    source = replaceOnce(
        source,
        'const AcceleratorMapping kDevToolsAcceleratorMap[] = {',
        '[[maybe_unused]] const AcceleratorMapping kDevToolsAcceleratorMap[] = {',
        relative, 'DevTools accelerator table definition');
  }
  return source;
});

// --- browser commands --------------------------------------------------------
const commands = 'chrome/browser/ui/browser_command_controller.cc';
edit(commands, (source, relative) => {
  const marker = '// TMB removes developer tools commands.';
  if (source.includes(marker)) return source;
  return replaceOnce(
      source,
      '    case IDC_DEV_TOOLS:\n'
          + '      ToggleDevToolsWindow(browser_, DevToolsToggleAction::Show(),\n'
          + '                           DevToolsOpenedByAction::kMainMenuOrMainShortcut);\n'
          + '      break;\n'
          + '    case IDC_DEV_TOOLS_CONSOLE:\n'
          + '      ToggleDevToolsWindow(browser_, DevToolsToggleAction::ShowConsolePanel(),\n'
          + '                           DevToolsOpenedByAction::kConsoleShortcut);\n'
          + '      break;\n'
          + '    case IDC_DEV_TOOLS_DEVICES:\n'
          + '      InspectUI::InspectDevices(browser_);\n'
          + '      break;\n'
          + '    case IDC_DEV_TOOLS_INSPECT:\n'
          + '      ToggleDevToolsWindow(browser_, DevToolsToggleAction::Inspect(),\n'
          + '                           DevToolsOpenedByAction::kInspectorModeShortcut);\n'
          + '      break;\n'
          + '    case IDC_DEV_TOOLS_TOGGLE:\n'
          + '      ToggleDevToolsWindow(browser_, DevToolsToggleAction::Toggle(),\n'
          + '                           DevToolsOpenedByAction::kToggleShortcut);\n'
          + '      break;\n',
      '    case IDC_DEV_TOOLS:\n'
          + '    case IDC_DEV_TOOLS_CONSOLE:\n'
          + '    case IDC_DEV_TOOLS_DEVICES:\n'
          + '    case IDC_DEV_TOOLS_INSPECT:\n'
          + '    case IDC_DEV_TOOLS_TOGGLE:\n'
          + '      ' + marker + '\n'
          + '      break;\n',
      relative, 'DevTools command handlers');
});

// --- page context menu -------------------------------------------------------
const contextMenu = 'chrome/browser/renderer_context_menu/render_view_context_menu.cc';
edit(contextMenu, (source, relative) => {
  const marker = '// TMB removes the Inspect Element context-menu item.';
  if (source.includes(marker)) return source;
  return replaceOnce(
      source,
      '  menu_model_.AddItemWithStringId(IDC_CONTENT_CONTEXT_INSPECTELEMENT,\n'
          + '                                  IDS_CONTENT_CONTEXT_INSPECTELEMENT);\n',
      '  ' + marker + '\n', relative, 'Inspect Element context-menu item');
});

console.log('TMB DevTools entry points removed (accelerators, commands, context menu).');
