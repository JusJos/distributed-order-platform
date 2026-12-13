import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// /api and /health go to the orchestrator; /svc/<name>/... goes to one participant service
// (health, live stock, and the /chaos switch used by the "what should go wrong?" scenarios).
const svc = (name, port) => ({
  [`/svc/${name}`]: {
    target: `http://127.0.0.1:${port}`,
    changeOrigin: true,
    rewrite: (path) => path.replace(`/svc/${name}`, ''),
  },
});

export default defineConfig({
  plugins: [react()],
  base: './', // relative asset paths, so the build can be hosted under a subfolder (jusjos.com/dopp/)
  server: {
    port: 3000,
    host: true,
    proxy: {
      '/api': { target: 'http://127.0.0.1:8080', changeOrigin: true },
      '/health': { target: 'http://127.0.0.1:8080', changeOrigin: true },
      ...svc('inventory', 8081),
      ...svc('payment', 8082),
      ...svc('shipping', 8083),
      ...svc('notification', 8084),
    },
  },
});
