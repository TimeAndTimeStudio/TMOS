// TMSystem — App Dispatcher & Pipeline
// Date: 2026-11-16

import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { hostGuard, originGuard, customHeaderGuard, setSecurityHeaders } from './security.js';
import { Router } from './router.js';
import { registerRoutes } from './routes.js';
import { createStaticServer } from './static.js';
import { createAuditLogger } from './audit.js';
import { UploadManager } from './upload.js';
import { TmuxWrapper } from './tmux.js';
import { StartupManager } from './startup.js';
import { createTmtProxy } from './tmt.js';
import { handleError, sendJson } from './errors.js';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const PROJECT_ROOT = path.resolve(__dirname, '..');

export function createApp(config, options = {}) {
  const router = new Router();
  const audit = createAuditLogger(config);
  const uploadManager = new UploadManager(config);
  const tmux = options.tmux || new TmuxWrapper(config);
  const startupManager = options.startupManager || new StartupManager(config, tmux);
  const tmtProxy = options.tmtProxy || createTmtProxy(config);

  const staticServer = createStaticServer(
    path.join(PROJECT_ROOT, 'public'),
    path.join(PROJECT_ROOT, 'tmt', 'web')
  );

  const context = {
    config,
    audit,
    uploadManager,
    tmux,
    startupManager,
    tmuxAvailable: options.tmuxAvailable ?? true,
    tmtProxy,
  };

  registerRoutes(router, context);

  return {
    router,
    context,
    handler: async (req, res) => {
      try {
        if (!hostGuard(req, res, config)) {
          return;
        }

        const urlPath = req.url.split('?')[0];
        const isApi = urlPath.startsWith('/api/') || urlPath === '/api';
        const isTmt = urlPath.startsWith('/tmt/') || urlPath === '/tmt';

        setSecurityHeaders(res, isApi || isTmt);

        if (isApi) {
          if (!originGuard(req, res)) return;
          if (!customHeaderGuard(req, res)) return;

          const handled = await router.handle(req, res, context);
          if (!handled) {
            sendJson(res, 404, { code: 'NOT_FOUND', message: 'Not found' });
          }
          return;
        }

        if (isTmt) {
          if (!originGuard(req, res)) return;
          if (!customHeaderGuard(req, res)) return;

          if (context.tmtProxy) {
            await context.tmtProxy(req, res);
          } else {
            sendJson(res, 503, { code: 'TMT_UNAVAILABLE', message: 'TMT backend proxy not initialized' });
          }
          return;
        }

        const staticHandled = await staticServer(req, res);
        if (!staticHandled) {
          sendJson(res, 404, { code: 'NOT_FOUND', message: 'Not found' });
        }
      } catch (err) {
        handleError(res, err);
      }
    },
  };
}
