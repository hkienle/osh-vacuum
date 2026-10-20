import { defineConfig, type Plugin } from 'vite'
import react from '@vitejs/plugin-react'
import tailwindcss from '@tailwindcss/vite'
import path from 'node:path'

/** Mounts the Express API (guides, image uploads and print files) inside the Vite dev server. */
function apiPlugin(): Plugin {
  return {
    name: 'caznic-build-api',
    async configureServer(server) {
      const { createApp } = await import('./server/app.mjs')
      server.middlewares.use(await createApp())
    },
  }
}

export default defineConfig({
  plugins: [react(), tailwindcss(), apiPlugin()],
  resolve: {
    alias: {
      '@': path.resolve(import.meta.dirname, './src'),
    },
  },
})
