import { LoaderCircle, Lock } from 'lucide-react'
import { createContext, useCallback, useContext, useEffect, useState, type FormEvent, type ReactNode } from 'react'
import { PageShell } from '@/components/Layout'
import { api, setEditorToken } from '@/lib/api'

interface EditorAuth {
  passwordRequired: boolean
  signOut: () => void
  /** Call when the API rejects the stored password. */
  expire: () => void
}

const EditorAuthContext = createContext<EditorAuth | null>(null)

export function useEditorAuth() {
  const ctx = useContext(EditorAuthContext)
  if (!ctx) throw new Error('useEditorAuth must be used inside EditorGate')
  return ctx
}

export function EditorGate({ children }: { children: ReactNode }) {
  const [status, setStatus] = useState<'checking' | 'locked' | 'open'>('checking')
  const [required, setRequired] = useState(false)
  const [password, setPassword] = useState('')
  const [error, setError] = useState('')
  const [busy, setBusy] = useState(false)

  const check = useCallback(() => {
    api.auth().then(
      (a) => {
        setRequired(a.required)
        setStatus(a.authorized ? 'open' : 'locked')
      },
      () => setStatus('locked'),
    )
  }, [])

  useEffect(check, [check])

  async function submit(e: FormEvent) {
    e.preventDefault()
    setBusy(true)
    setError('')
    try {
      await api.login(password)
      setEditorToken(password)
      setPassword('')
      check()
    } catch {
      setError('Wrong password')
    } finally {
      setBusy(false)
    }
  }

  const signOut = useCallback(() => {
    setEditorToken('')
    setStatus('locked')
  }, [])

  if (status === 'checking') {
    return (
      <PageShell>
        <div className="flex justify-center py-32 text-muted-foreground">
          <LoaderCircle className="size-6 animate-spin" />
        </div>
      </PageShell>
    )
  }

  if (status === 'locked') {
    return (
      <PageShell>
        <form onSubmit={submit} className="panel mx-auto mt-16 flex max-w-sm flex-col gap-4 p-6">
          <div className="flex items-center gap-2 text-lg font-semibold">
            <Lock className="size-4" /> Editor access
          </div>
          <p className="text-sm text-muted-foreground">Enter the editor password to create and edit guides.</p>
          <input
            type="password"
            className="input"
            placeholder="Password"
            value={password}
            onChange={(e) => setPassword(e.target.value)}
            autoFocus
            autoComplete="current-password"
          />
          {error && <p className="text-sm text-red-500">{error}</p>}
          <button className="btn btn-primary" disabled={busy || !password}>
            {busy && <LoaderCircle className="size-4 animate-spin" />} Unlock editor
          </button>
        </form>
      </PageShell>
    )
  }

  return (
    <EditorAuthContext.Provider value={{ passwordRequired: required, signOut, expire: signOut }}>
      {children}
    </EditorAuthContext.Provider>
  )
}
