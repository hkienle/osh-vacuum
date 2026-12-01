import { StrictMode } from 'react'
import { createRoot } from 'react-dom/client'
import { createBrowserRouter, Link, Outlet, redirect, RouterProvider, ScrollRestoration } from 'react-router-dom'
import { PageShell } from './components/Layout'
import { EditorGate } from './editor/EditorGate'
import { ThemeProvider } from './lib/theme'
import { EditorHome } from './pages/EditorHome'
import { GuideEditor } from './pages/GuideEditor'
import { GuideList } from './pages/GuideList'
import { GuideView } from './pages/GuideView'
import './index.css'

function Root() {
  return (
    <>
      <ScrollRestoration />
      <Outlet />
    </>
  )
}

function NotFound() {
  return (
    <PageShell>
      <div className="flex flex-col items-center gap-4 py-32 text-center">
        <h1 className="text-3xl font-bold">Page not found</h1>
        <Link to="/" className="pill">
          Back to all guides
        </Link>
      </div>
    </PageShell>
  )
}

const router = createBrowserRouter([
  {
    element: <Root />,
    children: [
      { path: '/', element: <GuideList /> },
      { path: '/pcb', loader: () => redirect('/', 301) },
      { path: '/guide/:slug', element: <GuideView /> },
      { path: '/guide/:slug/v/:version', element: <GuideView /> },
      {
        path: '/edit',
        element: (
          <EditorGate>
            <Outlet />
          </EditorGate>
        ),
        children: [
          { index: true, element: <EditorHome /> },
          { path: ':id', element: <GuideEditor /> },
        ],
      },
      { path: '*', element: <NotFound /> },
    ],
  },
])

createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <ThemeProvider>
      <RouterProvider router={router} />
    </ThemeProvider>
  </StrictMode>,
)
