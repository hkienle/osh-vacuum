import type { Guide, GuideSummary, GuideVersion } from './types'

const TOKEN_KEY = 'caznic-build-editor-token'

export function getEditorToken(): string {
  return localStorage.getItem(TOKEN_KEY) ?? ''
}

export function setEditorToken(token: string) {
  if (token) localStorage.setItem(TOKEN_KEY, token)
  else localStorage.removeItem(TOKEN_KEY)
}

export class ApiError extends Error {
  status: number
  constructor(status: number, message: string) {
    super(message)
    this.status = status
  }
}

async function request<T>(url: string, init: RequestInit = {}): Promise<T> {
  const headers = new Headers(init.headers)
  const token = getEditorToken()
  if (token) headers.set('x-editor-token', token)
  if (init.body && !(init.body instanceof FormData)) headers.set('content-type', 'application/json')
  const res = await fetch(url, { ...init, headers })
  if (!res.ok) {
    const body = await res.json().catch(() => ({}))
    throw new ApiError(res.status, body.error ?? `Request failed (${res.status})`)
  }
  return res.status === 204 ? (undefined as T) : res.json()
}

export const api = {
  auth: () => request<{ required: boolean; authorized: boolean }>('/api/auth'),
  login: (password: string) =>
    request<{ ok: boolean }>('/api/auth', { method: 'POST', body: JSON.stringify({ password }) }),
  listGuides: (drafts = false) => request<GuideSummary[]>(`/api/guides${drafts ? '?drafts=1' : ''}`),
  getGuide: (key: string, version?: string) =>
    request<Guide>(
      `/api/guides/${encodeURIComponent(key)}${version ? `/versions/${encodeURIComponent(version)}` : ''}`,
    ),
  listVersions: (key: string) => request<GuideVersion[]>(`/api/guides/${encodeURIComponent(key)}/versions`),
  createGuide: (guide: Partial<Guide>) =>
    request<Guide>('/api/guides', { method: 'POST', body: JSON.stringify(guide) }),
  saveGuide: (guide: Guide) =>
    request<Guide>(`/api/guides/${guide.id}`, { method: 'PUT', body: JSON.stringify(guide) }),
  deleteGuide: (id: string) => request<void>(`/api/guides/${id}`, { method: 'DELETE' }),
  upload: (file: File) => {
    const body = new FormData()
    body.append('file', file)
    return request<{ url: string }>('/api/uploads', { method: 'POST', body })
  },
}

/** Reads the natural size of an image file so annotations can use its coordinate space. */
export function readImageSize(src: string): Promise<{ width: number; height: number }> {
  return new Promise((resolve, reject) => {
    const img = new Image()
    img.onload = () => resolve({ width: img.naturalWidth, height: img.naturalHeight })
    img.onerror = () => reject(new Error('Could not read image'))
    img.src = src
  })
}

/** Public URL of a guide; the current version has no version segment. */
export function guidePath(slug: string, version?: string) {
  return version ? `/guide/${slug}/v/${encodeURIComponent(version)}` : `/guide/${slug}`
}
