// ==========================================================
// Config
// TMS launches this gateway with private credentials from the in-app TTS settings.
// Environment variables may still override these defaults when running standalone.
// ==========================================================

module.exports = {
  // EulerStream connection
  euler: {
    uniqueId: process.env.TMS_TIKTOK_USERNAME || "target_tiktok_username",   // TikTok uniqueId ที่จะดักฟัง (ไม่ใส่ @)
    apiKey: process.env.TMS_EULERSTREAM_API_KEY || "YOUR_EULERSTREAM_API_KEY",   // EulerStream API Key
    wsUrl: "wss://ws.eulerstream.com",
  },

  // HTTP POST output ปลายทาง (รับได้ทุกภาษา: Python/Go/PHP/AI/...)
  output: {
    url: process.env.TMS_TTS_EVENTS_URL || "http://127.0.0.1:8654/events",
    timeoutMs: 5000,
  },

  // Event Filter - เปิด(true) / ปิด(false) ผ่าน Code เท่านั้น
  filter: {
    comment: true,
    gift: true,
    like: false,
    follow: true,
    share: true,
    roomInfo: true,
    unknown: false,
  },

  // Reconnect behavior
  reconnect: {
    retryDelayMs: 5000,       // ใช้กับ 4404 (ไม่ live) / 4500 / 4555
    rateLimitDelayMs: 15000,  // ใช้กับ 4429 (connection เกิน)
  },
};
