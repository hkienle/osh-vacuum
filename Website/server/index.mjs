import express from 'express'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { createApp } from './app.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const DIST_DIR = path.resolve(process.env.DIST_DIR ?? path.join(ROOT, 'dist'))
const PORT = Number(process.env.PORT ?? 8080)
const HOST = process.env.HOST ?? '0.0.0.0'

const app = express()
app.disable('x-powered-by')
app.use(await createApp())
app.use('/assets', express.static(path.join(DIST_DIR, 'assets'), { maxAge: '1y', immutable: true }))
app.use(express.static(DIST_DIR, { index: false, maxAge: '1h' }))
app.get('*', (_req, res) => res.sendFile(path.join(DIST_DIR, 'index.html')))

app.listen(PORT, HOST, () => {
  console.log(`caznic build listening on http://${HOST}:${PORT}`)
  if (!process.env.EDITOR_PASSWORD) console.warn('EDITOR_PASSWORD is not set — the editor is open to everyone.')
})
