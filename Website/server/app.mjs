import { spawn } from 'node:child_process'
import express from 'express'
import multer from 'multer'
import { randomUUID, timingSafeEqual, createHash } from 'node:crypto'
import fs from 'node:fs/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const DATA_DIR = path.resolve(process.env.DATA_DIR ?? path.join(ROOT, 'data'))
const GUIDES_DIR = path.join(DATA_DIR, 'guides')
const UPLOADS_DIR = path.join(DATA_DIR, 'uploads')
const PRINTS_DIR = path.join(DATA_DIR, 'prints')
const PRINT_NAME = /^[a-z0-9][a-z0-9-]*\.(step|3mf)$/
// Frozen copies of earlier guide versions: versions/<guide id>/<version>.json. Never modified.
const VERSIONS_DIR = path.join(DATA_DIR, 'versions')
const DEFAULT_VERSION = '1.0'
const SEED_DIR = path.join(ROOT, 'seed')
const EDITOR_PASSWORD = process.env.EDITOR_PASSWORD ?? ''

const IMAGE_TYPES = new Map([
  ['image/jpeg', '.jpg'],
  ['image/png', '.png'],
  ['image/webp', '.webp'],
  ['image/gif', '.gif'],
  ['image/avif', '.avif'],
])

async function exists(p) {
  try {
    await fs.access(p)
    return true
  } catch {
    return false
  }
}

async function copyDir(from, to) {
  if (!(await exists(from))) return
  await fs.mkdir(to, { recursive: true })
  for (const name of await fs.readdir(from)) {
    const target = path.join(to, name)
    if (!(await exists(target))) await fs.copyFile(path.join(from, name), target)
  }
}

/** Creates the data directories and seeds the example guide on first start. */
async function initStorage() {
  await fs.mkdir(UPLOADS_DIR, { recursive: true })
  await fs.mkdir(PRINTS_DIR, { recursive: true })
  await fs.mkdir(VERSIONS_DIR, { recursive: true })
  const fresh = !(await exists(GUIDES_DIR))
  await fs.mkdir(GUIDES_DIR, { recursive: true })
  if (fresh) {
    await copyDir(path.join(SEED_DIR, 'guides'), GUIDES_DIR)
    await copyDir(path.join(SEED_DIR, 'uploads'), UPLOADS_DIR)
  }
}

const guideFile = (id) => path.join(GUIDES_DIR, `${id}.json`)
const isSafeId = (id) => typeof id === 'string' && /^[a-zA-Z0-9_-]{1,64}$/.test(id)
// Used in file names and URLs.
const isSafeVersion = (v) => typeof v === 'string' && /^[0-9A-Za-z][0-9A-Za-z._-]{0,31}$/.test(v)
const versionFile = (id, version) => path.join(VERSIONS_DIR, id, `${version}.json`)
// Numeric collation keeps a numbered series ("Part 2 …", "Part 10 …") in build order.
const collate = new Intl.Collator('en', { numeric: true, sensitivity: 'base' })

async function readGuides() {
  const names = (await fs.readdir(GUIDES_DIR)).filter((n) => n.endsWith('.json'))
  const guides = await Promise.all(
    names.map(async (n) => {
      try {
        return JSON.parse(await fs.readFile(path.join(GUIDES_DIR, n), 'utf8'))
      } catch {
        return null
      }
    }),
  )
  return guides.filter(Boolean)
}

async function writeJson(file, value) {
  await fs.mkdir(path.dirname(file), { recursive: true })
  const tmp = `${file}.${randomUUID()}.tmp`
  await fs.writeFile(tmp, JSON.stringify(value, null, 2))
  await fs.rename(tmp, file)
}

const writeGuide = (guide) => writeJson(guideFile(guide.id), guide)
const versionOf = (guide) => guide.version || DEFAULT_VERSION

/** Frozen versions of a guide, newest first. */
async function readVersions(id) {
  const dir = path.join(VERSIONS_DIR, id)
  if (!(await exists(dir))) return []
  const names = (await fs.readdir(dir)).filter((n) => n.endsWith('.json'))
  const versions = await Promise.all(
    names.map(async (n) => {
      try {
        return JSON.parse(await fs.readFile(path.join(dir, n), 'utf8'))
      } catch {
        return null
      }
    }),
  )
  return versions.filter(Boolean).sort((a, b) => collate.compare(b.version, a.version))
}

function httpError(status, message) {
  return Object.assign(new Error(message), { status })
}

function slugify(text) {
  return (
    String(text ?? '')
      .normalize('NFKD')
      .replace(/[\u0300-\u036f]/g, '')
      .toLowerCase()
      .replace(/[^a-z0-9]+/g, '-')
      .replace(/^-+|-+$/g, '')
      .slice(0, 80) || 'guide'
  )
}

function uniqueSlug(base, guides, ownId) {
  const taken = new Set(guides.filter((g) => g.id !== ownId).map((g) => g.slug))
  let slug = base
  for (let i = 2; taken.has(slug); i++) slug = `${base}-${i}`
  return slug
}

function summarize(guide, versions) {
  const firstImage = guide.steps?.find((s) => s.images?.length)?.images[0]
  return {
    id: guide.id,
    slug: guide.slug,
    version: versionOf(guide),
    versions: versions.map((v) => v.version),
    title: guide.title,
    product: guide.product,
    summary: guide.summary,
    difficulty: guide.difficulty,
    duration: guide.duration,
    published: guide.published,
    coverImage: guide.coverImage || firstImage?.src || '',
    ...(guide.coverImageDark || firstImage?.darkSrc
      ? { coverImageDark: guide.coverImageDark || firstImage?.darkSrc }
      : {}),
    stepCount: guide.steps?.length ?? 0,
    printCount: guide.prints?.length ?? 0,
    updatedAt: guide.updatedAt,
  }
}

function digest(value) {
  return createHash('sha256').update(String(value)).digest()
}

function isAuthorized(req) {
  if (!EDITOR_PASSWORD) return true
  const token = req.get('x-editor-token') ?? ''
  return timingSafeEqual(digest(token), digest(EDITOR_PASSWORD))
}

function requireEditor(req, res, next) {
  if (isAuthorized(req)) return next()
  res.status(401).json({ error: 'Editor password required' })
}

function sanitizePrints(prints) {
  if (!Array.isArray(prints)) return undefined
  const out = []
  for (const file of prints) {
    if (!file || typeof file !== 'object') continue
    const id = String(file.id ?? '')
    if (!/^[a-z0-9][a-z0-9-]{0,80}$/.test(id)) continue
    const when = typeof file.when === 'string' && /^[a-z0-9-]+$/.test(file.when) ? file.when : undefined
    const copies = Number.isInteger(file.copies) && file.copies > 1 ? file.copies : undefined
    const upload = (value) => (typeof value === 'string' && value.startsWith('/uploads/') ? value : undefined)
    const image = upload(file.image)
    const imageDark = upload(file.imageDark)
    out.push({
      id,
      name: String(file.name ?? id).slice(0, 120),
      group: ['upper', 'lower', 'core', 'lid', 'final'].includes(file.group) ? file.group : 'final',
      ...(when ? { when } : {}),
      ...(file.note ? { note: String(file.note).slice(0, 300) } : {}),
      ...(copies ? { copies } : {}),
      ...(image ? { image } : {}),
      ...(imageDark ? { imageDark } : {}),
      step: `/prints/${id}.step`,
      model: `/prints/${id}.3mf`,
    })
  }
  return out.length ? out : undefined
}

function sanitizeGuide(input, existing) {
  if (!input || typeof input !== 'object') throw httpError(400, 'Invalid guide payload')
  const now = new Date().toISOString()
  const version = String(input.version ?? existing?.version ?? DEFAULT_VERSION).trim()
  if (!isSafeVersion(version)) {
    throw httpError(400, 'The version may only contain letters, digits, dots, dashes and underscores, e.g. 1.1')
  }
  const prints = sanitizePrints(input.prints)
  return {
    id: existing?.id ?? randomUUID().slice(0, 8),
    slug: String(input.slug ?? ''),
    version,
    title: String(input.title ?? 'Untitled guide').slice(0, 200),
    product: String(input.product ?? ''),
    summary: String(input.summary ?? ''),
    introduction: String(input.introduction ?? ''),
    difficulty: ['easy', 'moderate', 'difficult'].includes(input.difficulty) ? input.difficulty : 'moderate',
    duration: String(input.duration ?? ''),
    coverImage: String(input.coverImage ?? ''),
    ...(typeof input.coverImageDark === 'string' && input.coverImageDark.startsWith('/uploads/')
      ? { coverImageDark: input.coverImageDark }
      : {}),
    published: Boolean(input.published),
    components: Array.isArray(input.components) ? input.components : [],
    steps: Array.isArray(input.steps) ? input.steps : [],
    // Options a reader can choose; steps with `when` only show for some of them.
    ...(Array.isArray(input.configurators) && input.configurators.length
      ? { configurators: input.configurators.filter((c) => c && typeof c === 'object') }
      : input.configurator && typeof input.configurator === 'object'
        ? { configurators: [input.configurator] }
        : {}),
    ...(prints ? { prints } : {}),
    createdAt: existing?.createdAt ?? now,
    updatedAt: now,
  }
}

export async function createApp() {
  await initStorage()

  const app = express()
  // Placeholder until the PCB page exists.
  app.get('/pcb', (_req, res) => res.redirect(301, '/'))

  const api = express.Router()
  api.use(express.json({ limit: '5mb' }))

  api.get('/health', (_req, res) => res.json({ ok: true }))

  api.get('/auth', (req, res) => {
    res.json({ required: Boolean(EDITOR_PASSWORD), authorized: isAuthorized(req) })
  })

  api.post('/auth', (req, res) => {
    const ok = !EDITOR_PASSWORD || timingSafeEqual(digest(req.body?.password ?? ''), digest(EDITOR_PASSWORD))
    res.status(ok ? 200 : 401).json({ ok })
  })

  api.get('/guides', async (req, res, next) => {
    try {
      const withDrafts = req.query.drafts === '1' && isAuthorized(req)
      const visible = (versions) => versions.filter((v) => withDrafts || v.published)
      const listed = (await readGuides()).filter((g) => withDrafts || g.published)
      const guides = (await Promise.all(listed.map(async (g) => summarize(g, visible(await readVersions(g.id))))))
        .sort((a, b) => collate.compare(a.product, b.product) || collate.compare(a.title, b.title))
      res.json(guides)
    } catch (err) {
      next(err)
    }
  })

  const findGuide = async (key) => (await readGuides()).find((g) => g.id === key || g.slug === key)

  api.get('/guides/:key', async (req, res, next) => {
    try {
      const guide = await findGuide(req.params.key)
      if (!guide || (!guide.published && !isAuthorized(req))) return res.status(404).json({ error: 'Guide not found' })
      res.json({ ...guide, version: versionOf(guide) })
    } catch (err) {
      next(err)
    }
  })

  /** The current version first, then the frozen ones, newest first. */
  api.get('/guides/:key/versions', async (req, res, next) => {
    try {
      const guide = await findGuide(req.params.key)
      const editor = isAuthorized(req)
      if (!guide || (!guide.published && !editor)) return res.status(404).json({ error: 'Guide not found' })
      const frozen = (await readVersions(guide.id)).filter((v) => v.published || editor)
      res.json([
        { version: versionOf(guide), current: true, published: guide.published, updatedAt: guide.updatedAt },
        ...frozen.map((v) => ({ version: v.version, current: false, published: v.published, releasedAt: v.releasedAt })),
      ])
    } catch (err) {
      next(err)
    }
  })

  api.get('/guides/:key/versions/:version', async (req, res, next) => {
    try {
      const guide = await findGuide(req.params.key)
      const editor = isAuthorized(req)
      if (!guide || !isSafeVersion(req.params.version)) return res.status(404).json({ error: 'Guide not found' })
      if (req.params.version === versionOf(guide)) {
        if (!guide.published && !editor) return res.status(404).json({ error: 'Guide not found' })
        return res.json({ ...guide, version: versionOf(guide) })
      }
      const file = versionFile(guide.id, req.params.version)
      const frozen = (await exists(file)) ? JSON.parse(await fs.readFile(file, 'utf8')) : null
      if (!frozen || (!frozen.published && !editor)) {
        return res.status(404).json({ error: `Version ${req.params.version} of this guide was not found` })
      }
      res.json(frozen)
    } catch (err) {
      next(err)
    }
  })

  api.post('/guides', requireEditor, async (req, res, next) => {
    try {
      const guides = await readGuides()
      const guide = sanitizeGuide(req.body ?? {})
      guide.slug = uniqueSlug(slugify(guide.slug || guide.title), guides, guide.id)
      await writeGuide(guide)
      res.status(201).json(guide)
    } catch (err) {
      next(err)
    }
  })

  api.put('/guides/:id', requireEditor, async (req, res, next) => {
    try {
      if (!isSafeId(req.params.id)) return res.status(400).json({ error: 'Invalid id' })
      const guides = await readGuides()
      const existing = guides.find((g) => g.id === req.params.id)
      if (!existing) return res.status(404).json({ error: 'Guide not found' })
      const guide = sanitizeGuide(req.body, existing)
      guide.slug = uniqueSlug(slugify(guide.slug || guide.title), guides, guide.id)
      // A new version number freezes the previous version as it was last saved.
      const previous = versionOf(existing)
      if (guide.version !== previous) {
        if (await exists(versionFile(guide.id, guide.version))) {
          return res.status(409).json({ error: `Version ${guide.version} is already frozen. Choose a new version number.` })
        }
        if (!(await exists(versionFile(guide.id, previous)))) {
          await writeJson(versionFile(guide.id, previous), { ...existing, version: previous, releasedAt: guide.updatedAt })
        }
      }
      await writeGuide(guide)
      res.json(guide)
    } catch (err) {
      next(err)
    }
  })

  api.delete('/guides/:id', requireEditor, async (req, res, next) => {
    try {
      if (!isSafeId(req.params.id)) return res.status(400).json({ error: 'Invalid id' })
      await fs.rm(guideFile(req.params.id), { force: true })
      await fs.rm(path.join(VERSIONS_DIR, req.params.id), { recursive: true, force: true })
      res.status(204).end()
    } catch (err) {
      next(err)
    }
  })

  const upload = multer({
    storage: multer.diskStorage({
      destination: UPLOADS_DIR,
      filename: (_req, file, cb) => cb(null, `${randomUUID()}${IMAGE_TYPES.get(file.mimetype)}`),
    }),
    limits: { fileSize: 20 * 1024 * 1024 },
    fileFilter: (_req, file, cb) => cb(null, IMAGE_TYPES.has(file.mimetype)),
  })

  api.post('/uploads', requireEditor, upload.single('file'), (req, res) => {
    if (!req.file) return res.status(400).json({ error: 'Upload a JPEG, PNG, WebP, GIF or AVIF image' })
    res.status(201).json({ url: `/uploads/${req.file.filename}` })
  })

  api.get('/prints.zip', async (req, res, next) => {
    try {
      const names = String(req.query.files ?? '')
        .split(',')
        .map((name) => name.trim())
        .filter(Boolean)
      if (!names.length || names.length > 80 || names.some((name) => !PRINT_NAME.test(name))) {
        return res.status(400).json({ error: 'Invalid file list' })
      }
      for (const name of names) {
        if (!(await exists(path.join(PRINTS_DIR, name)))) return res.status(404).json({ error: `${name} was not found` })
      }
      res.setHeader('Content-Type', 'application/zip')
      res.setHeader('Content-Disposition', 'attachment; filename="caznic-print.zip"')
      const zip = spawn('/usr/bin/zip', ['-j', '-', ...names], { cwd: PRINTS_DIR })
      zip.stdout.pipe(res)
      zip.stderr.resume()
      zip.on('error', next)
      zip.on('close', (code) => {
        if (code) res.destroy()
      })
    } catch (err) {
      next(err)
    }
  })

  api.use((_req, res) => res.status(404).json({ error: 'Not found' }))

  api.use((err, _req, res, _next) => {
    console.error(err)
    const status = err.status ?? (err instanceof multer.MulterError ? 400 : 500)
    res.status(status).json({ error: err.message ?? 'Server error' })
  })

  app.use('/api', api)
  app.use('/uploads', express.static(UPLOADS_DIR, { maxAge: '1y', immutable: true, fallthrough: false }))
  app.use(
    '/prints',
    express.static(PRINTS_DIR, {
      maxAge: '1h',
      fallthrough: false,
      setHeaders(res, filePath) {
        const name = path.basename(filePath)
        res.setHeader('Content-Disposition', `attachment; filename="${name}"`)
        if (name.endsWith('.3mf')) res.setHeader('Content-Type', 'model/3mf')
        if (name.endsWith('.step')) res.setHeader('Content-Type', 'model/step')
      },
    }),
  )

  return app
}
