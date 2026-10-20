/**
 * The purple ring shown while the 3D preview loads. It is a plain element rather than an SVG icon: the
 * browser turns a plain element's rotation over to the GPU, so it keeps spinning while the page is busy
 * downloading and building the model. An SVG icon's rotation runs on the page's own thread and freezes.
 */
export function PreviewSpinner() {
  return (
    <span
      role="status"
      aria-label="Loading 3D preview"
      className="block size-9 animate-spin rounded-full border-[3px] border-neon/20 border-t-neon will-change-transform"
    />
  )
}
