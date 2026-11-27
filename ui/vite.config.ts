import react from "@vitejs/plugin-react";
import { defineConfig } from "vite";

export default defineConfig({
  plugins: [react()],
  resolve: {
    alias: { "@": "/src" },
  },
  build: {
    outDir: "dist",
    emptyOutDir: true,
  },
  // 개발 서버(npm run dev)로 들어온 /api 요청을 egrixd로 전달
  server: {
    proxy: { "/api": "http://127.0.0.1:7749" },
  },
});
