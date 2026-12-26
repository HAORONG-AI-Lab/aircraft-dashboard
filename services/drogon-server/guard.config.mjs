/** @type {import("guard-ai").GuardConfig} */
export default {
  stack: "drogon",
  tools: ["antigravity","cursor","claude","copilot"],
  burnIn: true,
  strictReact: false,
  verify: {
    cmd: "npm run dev",
    url: "http://127.0.0.1:5173",
  },
};
