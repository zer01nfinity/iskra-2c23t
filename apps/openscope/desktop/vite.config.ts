import { defineConfig } from "vite";
import vue from "@vitejs/plugin-vue";

// Tauri serves the built files; in development it loads the dev server.
export default defineConfig({
  plugins: [vue()],
  clearScreen: false,
  server: { port: 5173, strictPort: true },
  build: { target: "safari15", outDir: "dist", emptyOutDir: true },
});
