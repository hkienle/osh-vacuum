import { useEffect, useRef, useState } from 'react'
import * as THREE from 'three'
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js'
import { RoomEnvironment } from 'three/examples/jsm/environments/RoomEnvironment.js'
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js'
import { toCreasedNormals } from 'three/examples/jsm/utils/BufferGeometryUtils.js'
import { OPEN } from '@/lib/config'
import { useTheme } from '@/lib/theme'
import type { BuildConfig, ConfigOption, Configurator } from '@/lib/types'
import { PreviewSpinner } from './PreviewSpinner'

const PICTURE = { light: '#f4f5f7', dark: '#14161c' }
/** How far the context fades into the background, 0 to 1. */
const CONTEXT_FADE = 0.45
const DEG = Math.PI / 180

/** Camera direction in the model's (z-up) frame, as in the guide's pictures: front slot at the top. */
function viewDirection(az: number, el: number) {
  const [a, e] = [az * DEG, el * DEG]
  return new THREE.Vector3(Math.cos(e) * Math.cos(a), Math.sin(e), -Math.cos(e) * Math.sin(a))
}

/** A soft round shadow under the model, so it does not float in the void. */
function contactShadow(radius: number, dark: boolean) {
  const canvas = document.createElement('canvas')
  canvas.width = canvas.height = 128
  const ctx = canvas.getContext('2d')!
  const gradient = ctx.createRadialGradient(64, 64, 0, 64, 64, 64)
  gradient.addColorStop(0, dark ? 'rgba(0,0,0,0.55)' : 'rgba(20,24,40,0.22)')
  gradient.addColorStop(0.55, dark ? 'rgba(0,0,0,0.25)' : 'rgba(20,24,40,0.1)')
  gradient.addColorStop(1, 'rgba(0,0,0,0)')
  ctx.fillStyle = gradient
  ctx.fillRect(0, 0, 128, 128)
  const mesh = new THREE.Mesh(
    new THREE.PlaneGeometry(radius * 2.6, radius * 2.6),
    new THREE.MeshBasicMaterial({ map: new THREE.CanvasTexture(canvas), transparent: true, depthWrite: false }),
  )
  mesh.rotation.x = -Math.PI / 2
  return mesh
}

/** A piece of an option that moves on its own as the option goes in, during part of the motion (0 to 1). */
interface Mover {
  name: string
  path: THREE.Vector3[]
  start: number
  end: number
  /** Turned back by `angle` degrees about z through `center` until the path is done, then turned home in the rest of the motion after `split`. */
  twist?: { angle: number; center: THREE.Vector2; split: number }
}

/** Share of a twisting option's motion spent turning it. */
const TWIST_WEIGHT = 0.9

/** Milliseconds per unit of an option's motion; a single insert takes 1.25 units. */
const PACE = 600
/** How long the camera takes between two steps, in milliseconds: a short hop to a half turn. */
const GLIDE_MIN = 560
const GLIDE_MAX = 880
/** OrbitControls speed for the overview: one full turn takes 60 / speed seconds. */
const SPIN_SPEED = 2.5
const OUT = 90
/** Fade amount from which an insert counts as fully there. */
const FULL = 0.999

const easeInOut = (u: number) => (u < 0.5 ? 4 * u ** 3 : 1 - (-2 * u + 2) ** 3 / 2)
/** Quartic in and out: quick through the middle, and it comes to rest exactly at the end of its time. */
const glideEase = (u: number) => (u < 0.5 ? 8 * u ** 4 : 1 - (-2 * u + 2) ** 4 / 2)

/** The point a share `e` of the way along a path of straight segments. */
function along(path: THREE.Vector3[], e: number, out: THREE.Vector3) {
  const lengths = path.slice(1).map((p, i) => p.distanceTo(path[i]))
  let rest = e * lengths.reduce((a, b) => a + b, 0)
  for (const [i, length] of lengths.entries()) {
    if (rest <= length || i === lengths.length - 1) return out.lerpVectors(path[i], path[i + 1], length ? Math.min(1, rest / length) : 1)
    rest -= length
  }
  return out.copy(path.at(-1)!)
}

/**
 * Splits an option (in the first slot, CAD frame: outward +y, up +z) into pieces that go in one after another,
 * as in the guide: a single insert slides in from outside and down under the lid's edge at the centre, with
 * everything it holds (the back handle's button); the halves of a paired one slide in from either side, then
 * the joining screw. The screws from above come last. An option with `enter` moves in as one piece along it,
 * and with `twist` it then turns to lock, like a bayonet.
 */
function rig(template: THREE.Object3D, pair: boolean, enter?: [number, number, number], twist?: ConfigOption['twist']) {
  const pieces = new Map<string, THREE.Object3D[]>()
  const size = new THREE.Vector3()
  const center = new THREE.Vector3()
  for (const mesh of [...template.children]) {
    if (!(mesh instanceof THREE.Mesh)) continue
    mesh.geometry.computeBoundingBox()
    mesh.geometry.boundingBox!.getSize(size)
    mesh.geometry.boundingBox!.getCenter(center)
    const kind = enter
      ? 'body'
      : /screw/.test(mesh.name)
      ? size.z >= Math.max(size.x, size.y)
        ? 'screws'
        : 'joint'
      : pair
        ? center.y >= 0
          ? 'first'
          : 'second'
        : 'body'
    pieces.set(kind, [...(pieces.get(kind) ?? []), mesh])
  }
  const v = (y: number, z = 0) => new THREE.Vector3(0, y, z)
  // A single insert's last stretch is diagonal, 45 degrees up and out from its seat, to clear the lid's edge.
  const stages: [string, THREE.Vector3[], number][] = enter
    ? [['body', [new THREE.Vector3(...enter).setLength(OUT), new THREE.Vector3()], twist ? 1 + TWIST_WEIGHT : 1]]
    : pair
    ? [
        ['first', [v(OUT), v(0)], 1],
        ['second', [v(-OUT), v(0)], 1],
        ['joint', [v(-40), v(0)], 0.5],
        ['screws', [v(0, 30), v(0)], 0.5],
      ]
    : [
        ['body', [v(OUT + 32, 32), v(32, 32), v(0)], 1],
        ['screws', [v(0, 30), v(0)], 0.5],
      ]
  const movers: Mover[] = []
  let t = 0
  for (const [name, path, weight] of stages) {
    const meshes = pieces.get(name)
    if (!meshes) continue
    const group = new THREE.Group()
    group.name = `mover-${name}`
    group.add(...meshes)
    template.add(group)
    movers.push({
      name: group.name,
      path,
      start: t,
      end: t + weight,
      ...(twist && enter
        ? { twist: { angle: twist.angle, center: new THREE.Vector2(...twist.center), split: 1 / (1 + TWIST_WEIGHT) } }
        : {}),
    })
    t += weight * 0.75
  }
  const total = movers.at(-1)?.end ?? 1
  for (const m of movers) {
    m.start /= total
    m.end /= total
  }
  return { movers, duration: total * PACE }
}

/** Geometry and materials of loaded models, shared by every preview of the same model. */
const shared = new WeakSet<object>()
const models = new Map<string, Promise<THREE.Object3D>>()

/**
 * Loads a model once and hands every preview the same prepared scene (outlines and creased normals done), so
 * the pictures on the summary open without parsing the file again.
 */
function loadModel(url: string): Promise<THREE.Object3D> {
  let model = models.get(url)
  if (!model) {
    model = new GLTFLoader().loadAsync(url).then((gltf) => {
      const root = gltf.scene
      const edges = new THREE.LineBasicMaterial({ color: '#2a2d36', transparent: true, opacity: 0.35 })
      root.traverse((o) => {
        if (!(o instanceof THREE.Mesh)) return
        const material = o.material as THREE.MeshStandardMaterial
        material.roughness = Math.max(material.roughness, 0.55)
        material.metalness = Math.min(material.metalness, 0.6)
        o.add(new THREE.LineSegments(new THREE.EdgesGeometry(o.geometry, 30), edges))
        o.geometry = toCreasedNormals(o.geometry, 35 * DEG)
      })
      root.traverse((o) => {
        if (o instanceof THREE.Mesh || o instanceof THREE.LineSegments) {
          shared.add(o.geometry)
          for (const m of [o.material].flat()) shared.add(m)
        }
      })
      return root
    })
    model.catch(() => models.delete(url))
    models.set(url, model)
  }
  return model
}

export type PreviewFocus = { configurator: string; slot?: string }

/** A view the camera eases toward: where it looks, from which direction, and how wide a sphere to keep in frame. */
interface Shot {
  target: THREE.Vector3
  dir: THREE.Vector3
  radius: number
}

/**
 * Interactive model of one or more configurable parts. The model holds the bare part (node `base`) and each
 * option in its first place; copies are turned into the other slots and shown as chosen. An optional `context`
 * node is faded and left out of the framing. A `focus` moves the camera to one part of a shared model.
 */
export default function LidPreview({
  configurators,
  config,
  focus,
  onSelect,
  markFocused = true,
  spin = false,
}: {
  configurators: Configurator[]
  config: BuildConfig
  focus?: PreviewFocus
  /** Makes the slot labels buttons; called with the slot's key when one is clicked. */
  onSelect?: (slot: string) => void
  /** Whether the label of the focused slot is marked. Off where the focus only picks the viewpoint. */
  markFocused?: boolean
  /** Turns the camera around the focused part. The slot labels stay hidden while it turns. */
  spin?: boolean
}) {
  const { resolved } = useTheme()
  const mount = useRef<HTMLDivElement>(null)
  const labels = useRef<Record<string, HTMLButtonElement | null>>({})
  const apply = useRef<(config: BuildConfig) => void>(() => {})
  const focusRef = useRef(focus)
  focusRef.current = focus
  const spinRef = useRef(spin)
  spinRef.current = spin
  const [state, setState] = useState<'loading' | 'ready' | 'error'>('loading')
  const labeled = configurators.find((c) => c.slots.length > 1) ?? configurators[0]
  const model = configurators.find((c) => c.model)?.model ?? ''
  const rigKey = configurators
    .map((c) => `${c.id}:${c.options.map((o) => o.id).join(',')}:${c.slots.map((s) => `${s.key}@${s.turn}`).join(',')}`)
    .join('|')

  useEffect(() => {
    const el = mount.current
    if (!el || !model) return
    let disposed = false

    const picture = PICTURE[resolved]
    const renderer = new THREE.WebGLRenderer({ antialias: true })
    renderer.setPixelRatio(Math.min(devicePixelRatio, 2))
    renderer.toneMapping = THREE.NeutralToneMapping
    el.appendChild(renderer.domElement)
    renderer.domElement.className = 'block size-full outline-none'

    const scene = new THREE.Scene()
    scene.background = new THREE.Color(picture)
    const pmrem = new THREE.PMREMGenerator(renderer)
    const environment = pmrem.fromScene(new RoomEnvironment(), 0.04).texture
    scene.environment = environment
    scene.environmentIntensity = 0.75
    const key = new THREE.DirectionalLight('#ffffff', 1.4)
    key.position.set(-1, 2, 1.5)
    scene.add(key, new THREE.HemisphereLight('#ffffff', '#c8ccd6', 0.5))

    const camera = new THREE.PerspectiveCamera(28, 1, 1, 5000)
    const controls = new OrbitControls(camera, renderer.domElement)
    controls.enableDamping = true
    controls.enablePan = false
    // The page scrolls with the wheel and vertical swipes; dragging sideways turns the model.
    controls.enableZoom = false
    controls.minPolarAngle = 10 * DEG
    // A part that sits underneath can be turned to below.
    controls.maxPolarAngle = (configurators.some((c) => (c.view?.el ?? 0) < 0) ? 170 : 100) * DEG
    renderer.domElement.style.touchAction = 'pan-y'

    let dirty = true
    let dragging = false
    controls.addEventListener('change', () => (dirty = true))
    controls.addEventListener('start', () => (dragging = true))
    controls.addEventListener('end', () => (dragging = false))
    const anchors: Record<string, THREE.Vector3> = {}
    const point = new THREE.Vector3()
    /** Radius of the sphere the camera keeps in view, once the model is loaded. */
    let frameRadius = 0

    const resize = () => {
      const { width, height } = el.getBoundingClientRect()
      if (!width || !height) return
      renderer.setSize(width, height, false)
      camera.aspect = width / height
      camera.updateProjectionMatrix()
      if (frameRadius) {
        // Fit to the narrower of the two directions, so a tall, narrow view does not crop the sides.
        const half = Math.min(camera.fov * DEG, 2 * Math.atan(Math.tan((camera.fov * DEG) / 2) * camera.aspect)) / 2
        const offset = camera.position.clone().sub(controls.target)
        camera.position.copy(controls.target).addScaledVector(offset.normalize(), (frameRadius * 0.92) / Math.sin(half))
        controls.update()
      }
      dirty = true
    }
    const observer = new ResizeObserver(resize)
    observer.observe(el)

    let animate = (_now: number) => {}
    let lastFrame = performance.now()
    renderer.setAnimationLoop((now) => {
      animate(now)
      const frame = Math.min(now - lastFrame, 50) / 1000
      lastFrame = now
      controls.update(frame)
      if (!dirty) return
      dirty = false
      renderer.render(scene, camera)
      const { width, height } = el.getBoundingClientRect()
      const showLabels = !spinRef.current && (!focusRef.current || focusRef.current.configurator === labeled?.id)
      for (const [slot, anchor] of Object.entries(anchors)) {
        const label = labels.current[slot]
        if (!label) continue
        point.copy(anchor).project(camera)
        label.style.transform = `translate(${((point.x + 1) / 2) * width}px, ${((1 - point.y) / 2) * height}px) translate(-50%, -50%)`
        label.style.opacity = showLabels ? '1' : '0'
        label.style.pointerEvents = showLabels ? 'auto' : 'none'
        label.tabIndex = showLabels ? 0 : -1
        label.ariaHidden = showLabels ? null : 'true'
      }
    })

    loadModel(model)
      .then((prepared) => {
        if (disposed) return
        // A copy of the shared scene: geometry and materials are shared, so the next preview skips the heavy work.
        const root = prepared.clone(true)

        // Nodes are in the CAD frame (z up) under one node that stands them up; turns are about the CAD z axis.
        const base = root.getObjectByName('base')
        const frame = base?.parent
        if (!base || !frame) throw new Error('The preview model has no base')
        const context = frame.getObjectByName('context')
        if (context) {
          // Faded, so the part being configured stands out; its materials are shared with that part.
          const faded = new Map<THREE.Material, THREE.Material>()
          const fadedEdges = new THREE.LineBasicMaterial({ color: '#2a2d36', transparent: true, opacity: 0.12 })
          const background = new THREE.Color(picture)
          context.traverse((o) => {
            if (o instanceof THREE.LineSegments) o.material = fadedEdges
            else if (o instanceof THREE.Mesh) {
              const material = o.material as THREE.MeshStandardMaterial
              if (!faded.has(material)) {
                const copy = material.clone()
                copy.color.lerp(background, CONTEXT_FADE)
                copy.envMapIntensity = 1 - CONTEXT_FADE / 2
                faded.set(material, copy)
              }
              o.material = faded.get(material)!
            }
          })
          frame.remove(context)
        }
        // Framed for the tallest option, so the view does not jump as options change.
        const box = new THREE.Box3().setFromObject(base)
        const full = new THREE.Box3().setFromObject(frame)
        const ground = new THREE.Box3().setFromObject(context ?? frame).min.y
        if (context) frame.add(context)
        const copies: {
          node: THREE.Object3D
          slots: string[]
          option: string
          pieces: { object: THREE.Object3D; mover: Mover }[]
          duration: number
          /** 0 out of the lid, 1 in place. */
          progress: number
          chosen: boolean
        }[] = []
        // While an insert fades, it is first drawn into the depth buffer only. Its colour then lands on the
        // surface nearest the camera, so it fades as one solid and nothing inside shows through. The
        // offset keeps that colour pass from fighting its own depth.
        const depthOnly = new THREE.MeshBasicMaterial({
          colorWrite: false,
          transparent: true,
          side: THREE.DoubleSide,
          polygonOffset: true,
          polygonOffsetFactor: 1,
          polygonOffsetUnits: 1,
        })
        for (const source of configurators) {
          for (const option of source.options) {
            const template = frame.getObjectByName(option.id)
            if (!template) continue
            frame.remove(template)
            const { movers, duration } = rig(template, option.pair === true, option.enter, option.twist)
            const places = option.pair
              ? source.pairs.map((p) => ({ slots: p.slots, turn: p.turn }))
              : source.slots
                  .filter((s) => !option.only || option.only.includes(s.key))
                  .map((s) => ({ slots: [s.key], turn: s.turn }))
            for (const place of places) {
              const node = template.clone()
              // Each copy fades on its own, so it needs materials the others do not share.
              const prepasses: [THREE.Mesh, THREE.Mesh][] = []
              node.traverse((o) => {
                if (!(o instanceof THREE.Mesh) && !(o instanceof THREE.LineSegments)) return
                const source = [o.material].flat()
                const clones = source.map((m) => {
                  const copy = m.clone()
                  copy.userData.restOpacity = copy.opacity
                  copy.transparent = true
                  return copy
                })
                o.material = Array.isArray(o.material) ? clones : clones[0]
                // Drawn after the lid and the other inserts, and after its own depth pass.
                o.renderOrder = 2
                if (o instanceof THREE.Mesh) {
                  const pre = new THREE.Mesh(o.geometry, depthOnly)
                  pre.userData.depthOnly = true
                  pre.renderOrder = 1
                  pre.visible = false
                  prepasses.push([o, pre])
                }
              })
              for (const [mesh, pre] of prepasses) mesh.add(pre)
              node.rotation.z = place.turn * DEG
              node.visible = false
              frame.add(node)
              const pieces = movers.map((mover) => ({ object: node.getObjectByName(mover.name)!, mover }))
              copies.push({ node, slots: place.slots, option: option.id, pieces, duration, progress: 0, chosen: false })
            }
          }
        }
        scene.add(root)

        const center = box.getCenter(new THREE.Vector3())
        const bottom = Math.min(box.min.y, full.min.y)
        const height = full.max.y - bottom
        const radius = Math.hypot(box.max.x - box.min.x, height, box.max.z - box.min.z) / 2
        const shadow = contactShadow(Math.max(box.max.x - box.min.x, box.max.z - box.min.z) / 2, resolved === 'dark')
        shadow.position.set(center.x, ground - 0.5, center.z)
        scene.add(shadow)

        // Labels sit just outside the rim, over each slot of the part that has several.
        const labeledSlots = (labeled?.slots.length ?? 0) > 1 ? labeled!.slots : []
        for (const slot of labeledSlots) {
          const a = (90 + slot.turn) * DEG
          const r = Math.max(box.max.x - box.min.x, box.max.z - box.min.z) / 2 + 14
          anchors[slot.key] = new THREE.Vector3(center.x + Math.cos(a) * r, box.max.y, center.z - Math.sin(a) * r)
        }

        const boxOf = (ids: string[], slot?: string) => {
          const out = new THREE.Box3()
          for (const copy of copies) {
            if (!ids.includes(copy.option)) continue
            // A paired option spans two slots, so it is not one slot's insert.
            if (slot && (copy.slots.length !== 1 || copy.slots[0] !== slot)) continue
            out.expandByObject(copy.node)
          }
          return out
        }
        const around = (target: THREE.Vector3, region: THREE.Box3) => {
          let reach = 0
          const { min, max } = region
          for (const x of [min.x, max.x]) {
            for (const y of [min.y, max.y]) {
              for (const z of [min.z, max.z]) reach = Math.max(reach, target.distanceTo(new THREE.Vector3(x, y, z)))
            }
          }
          return reach || 1
        }
        const shots = new Map<string, Shot>()
        const lidSource = configurators.find((c) => c.id === 'lid') ?? (labeledSlots.length ? labeled : undefined)
        if (lidSource) {
          // The plate that fills a slot. Grips rise far above it, so they are not what the camera fits.
          const plates = lidSource.options.filter((o) => !o.grip && !o.pair).map((o) => o.id)
          // Every slot is seen from the same point, the middle of the lid; only the direction turns.
          const lidRegion = boxOf(plates)
          if (!lidRegion.isEmpty()) {
            const target = lidRegion.getCenter(new THREE.Vector3())
            let reach = 0
            for (const slot of lidSource.slots) {
              const region = boxOf(plates, slot.key)
              if (!region.isEmpty()) reach = Math.max(reach, around(region.getCenter(new THREE.Vector3()), region))
            }
            for (const slot of lidSource.slots) {
              shots.set(`${lidSource.id}:${slot.key}`, {
                target,
                dir: viewDirection(90 + slot.turn, 42).normalize(),
                // The lid with room around it, so the slot reads against it.
                radius: (reach || around(target, lidRegion)) * 2.4,
              })
            }
          }
        }
        for (const source of configurators) {
          if (source.slots.length > 1 || !source.view) continue
          // The insert in the middle of the lid is seen from the same point and distance as the lid slots.
          const lidShot = source.id === 'center' ? [...shots].find(([key]) => key.startsWith('lid:'))?.[1] : undefined
          if (lidShot) {
            // The same centre, a little closer, since only the middle matters here.
            shots.set(source.id, { ...lidShot, dir: viewDirection(source.view.az, source.view.el).normalize(), radius: lidShot.radius * 0.9 })
            continue
          }
          // The adapter itself. The core and the dust bin stay in view only where they sit beside it.
          const region = boxOf(source.options.map((o) => o.id))
          if (region.isEmpty()) continue
          const target = region.getCenter(new THREE.Vector3())
          shots.set(source.id, {
            target,
            dir: viewDirection(source.view.az, source.view.el).normalize(),
            radius: around(target, region),
          })
        }
        const shotFor = (next: PreviewFocus | undefined) =>
          next ? shots.get(`${next.configurator}:${next.slot ?? ''}`) ?? shots.get(next.configurator) : undefined

        const home = configurators[0]
        const homeView = home?.view ?? { az: -70, el: 42 }
        const opening = shotFor(focusRef.current)
        controls.target.copy(opening?.target ?? center.clone().setY(bottom + height * 0.4))
        camera.position.copy(controls.target).add(opening?.dir ?? viewDirection(homeView.az, homeView.el))
        frameRadius = opening?.radius ?? radius

        const still = matchMedia('(prefers-reduced-motion: reduce)')
        const fade = (root: THREE.Object3D, amount: number) => {
          root.traverse((o) => {
            if (o.userData.depthOnly) {
              o.visible = amount > 0 && amount < FULL
              return
            }
            if (!(o instanceof THREE.Mesh) && !(o instanceof THREE.LineSegments)) return
            for (const m of [o.material].flat()) {
              const rest = (m.userData.restOpacity as number) ?? 1
              m.opacity = rest * amount
              // Left on from the clone, so opacity can change without rebuilding the shader.
              m.transparent = true
              // Fading, the depth pass above holds the depth; at rest the insert writes it like any solid.
              m.depthWrite = amount >= FULL && o instanceof THREE.Mesh
            }
          })
        }
        const pose = (copy: (typeof copies)[number]) => {
          let showing = false
          for (const { object, mover } of copy.pieces) {
            const u = Math.min(1, Math.max(0, (copy.progress - mover.start) / (mover.end - mover.start)))
            const shown = easeInOut(u)
            object.visible = shown > 0.02
            if (object.visible) showing = true
            fade(object, shown)
            if (!mover.twist) {
              along(mover.path, shown, object.position)
              continue
            }
            const { angle, center, split } = mover.twist
            along(mover.path, easeInOut(Math.min(1, u / split)), object.position)
            const a = -angle * (1 - easeInOut(Math.max(0, (u - split) / (1 - split)))) * DEG
            object.rotation.z = a
            // About the bayonet axis rather than the group's origin: shift by center - R·center.
            object.position.x += center.x - (center.x * Math.cos(a) - center.y * Math.sin(a))
            object.position.y += center.y - (center.x * Math.sin(a) + center.y * Math.cos(a))
          }
          copy.node.visible = showing
        }
        const spherical = new THREE.Spherical()
        const wantSpherical = new THREE.Spherical()
        const offset = new THREE.Vector3()
        // The camera move in progress, from where it started to the shot it eases toward.
        let glide:
          | { key: string; start: number; duration: number; theta: number; phi: number; radius: number; target: THREE.Vector3; frame: number; dTheta: number; settled: boolean }
          | undefined
        let last = performance.now()
        // The view the turntable last settled on, so a drag resumes the spin instead of rewinding.
        let spun = ''
        let spinningBefore = false
        animate = (now) => {
          const dt = Math.min(now - last, 50)
          last = now
          // Seen from below, the shadow would cover the model.
          shadow.visible = camera.position.y > shadow.position.y
          for (const copy of copies) {
            const target = copy.chosen ? 1 : 0
            if (copy.progress === target) continue
            // An insert waits until the one it replaces has left the slot; paired ones all span the centre.
            const inTheWay = (o: (typeof copies)[number]) =>
              o.slots.some((s) => copy.slots.includes(s)) || (o.slots.length > 1 && copy.slots.length > 1)
            const blocked = copy.chosen && copies.some((o) => o !== copy && !o.chosen && o.progress > 0 && inTheWay(o))
            if (blocked) continue
            const step = still.matches ? 1 : dt / (copy.chosen ? copy.duration : copy.duration * 0.6)
            copy.progress = copy.chosen ? Math.min(1, copy.progress + step) : Math.max(0, copy.progress - step)
            pose(copy)
            dirty = true
          }
          const shot = shotFor(focusRef.current)
          const focus = focusRef.current
          const key = focus ? `${focus.configurator}:${focus.slot ?? ''}` : ''
          const spinning = spinRef.current && !still.matches
          // The first slot uses the same shot as the turntable. Drop the settled move so the camera eases in from wherever it has turned.
          if (spinningBefore && !spinning) {
            glide = undefined
            controls.autoRotate = false
          }
          spinningBefore = spinning
          if (!spinning) spun = ''
          if (dragging) {
            glide = undefined
            controls.autoRotate = false
          } else if (spinning && glide === undefined && spun === key && shot) {
            controls.autoRotate = true
            controls.autoRotateSpeed = SPIN_SPEED
            dirty = true
          } else if (!dragging && shot) {
            const half = Math.min(camera.fov * DEG, 2 * Math.atan(Math.tan((camera.fov * DEG) / 2) * camera.aspect)) / 2
            const wantDist = (shot.radius * 0.92) / Math.sin(half)
            wantSpherical.setFromVector3(shot.dir.clone().multiplyScalar(Math.max(wantDist, 1)))
            if (!glide || glide.key !== key) {
              // A new move starts from wherever the camera is now.
              offset.copy(camera.position).sub(controls.target)
              if (offset.lengthSq() < 1e-4) offset.copy(shot.dir)
              spherical.setFromVector3(offset)
              if (!Number.isFinite(spherical.radius) || spherical.radius < 1) spherical.radius = wantDist
              let dTheta = Math.atan2(Math.sin(wantSpherical.theta - spherical.theta), Math.cos(wantSpherical.theta - spherical.theta))
              // Opposite slots are half a turn apart. The near arc crosses the lid; go round the other way.
              if (Math.abs(dTheta) > Math.PI - 0.25) dTheta -= Math.sign(dTheta) * 2 * Math.PI
              const turn = Math.max(Math.abs(dTheta), Math.abs(wantSpherical.phi - spherical.phi))
              glide = {
                key,
                start: now,
                duration: still.matches ? 0 : GLIDE_MIN + (GLIDE_MAX - GLIDE_MIN) * Math.min(1, turn / Math.PI),
                theta: spherical.theta,
                phi: spherical.phi,
                radius: spherical.radius,
                target: controls.target.clone(),
                frame: frameRadius,
                dTheta,
                settled: false,
              }
            }
            const u = glide.duration <= 0 ? 1 : Math.min(1, Math.max(0, (now - glide.start) / glide.duration))
            const e = glideEase(u)
            controls.target.lerpVectors(glide.target, shot.target, e)
            spherical.theta = glide.theta + glide.dTheta * e
            spherical.phi = glide.phi + (wantSpherical.phi - glide.phi) * e
            spherical.radius = glide.radius + (wantDist - glide.radius) * e
            spherical.makeSafe()
            offset.setFromSpherical(spherical)
            // A straight blend of the two shots passes through the body. While the
            // orbit is still turning, keep the camera outside the machine.
            const travel = Math.hypot(glide.dTheta * (1 - e), (wantSpherical.phi - glide.phi) * (1 - e))
            if (travel > 0.05) {
              const fromCenter = controls.target.clone().add(offset).sub(center)
              const clear = radius * 1.04
              if (fromCenter.length() < clear) spherical.radius += clear - fromCenter.length()
              offset.setFromSpherical(spherical)
            }
            frameRadius = glide.frame + (shot.radius - glide.frame) * e
            const arrived = u >= 1
            if (arrived && spinning) {
              // Land on the shot once. After that the controls keep the turn going.
              if (!glide.settled) camera.position.copy(controls.target).add(offset)
              controls.autoRotate = true
              controls.autoRotateSpeed = SPIN_SPEED
              spun = key
              dirty = true
            } else {
              controls.autoRotate = false
              camera.position.copy(controls.target).add(offset)
              if (u < 1 || !glide.settled) dirty = true
            }
            glide.settled = arrived
          }
        }
        apply.current = (config) => {
          for (const copy of copies) copy.chosen = copy.slots.every((s) => config[s] === copy.option && config[s] !== OPEN)
        }
        apply.current(config)
        resize()
        setState('ready')
      })
      .catch(() => !disposed && setState('error'))

    return () => {
      disposed = true
      apply.current = () => {}
      observer.disconnect()
      renderer.setAnimationLoop(null)
      controls.dispose()
      scene.traverse((o) => {
        if (o instanceof THREE.Mesh || o instanceof THREE.LineSegments) {
          // What the copies share with the loaded model stays; the next preview uses it again.
          if (!shared.has(o.geometry)) o.geometry.dispose()
          for (const m of [o.material].flat()) {
            if (shared.has(m)) continue
            m.map?.dispose()
            m.dispose()
          }
        }
      })
      environment.dispose()
      pmrem.dispose()
      renderer.dispose()
      // Several previews can be open at once, and browsers allow only a few canvases.
      renderer.forceContextLoss()
      renderer.domElement.remove()
    }
    // Set up once per model and theme; choices and the focused part are applied without reloading it.
  }, [model, rigKey, resolved])

  useEffect(() => apply.current(config), [config])

  return (
    <div className="relative size-full overflow-hidden bg-picture">
      <div ref={mount} className="absolute inset-0" />
      {labeled && !spin && labeled.slots.length > 1 && labeled.slots.map((slot) => (
        <button
          key={slot.key}
          type="button"
          ref={(node) => {
            labels.current[slot.key] = node
          }}
          onClick={() => onSelect?.(slot.key)}
          aria-label={`${slot.name} slot`}
          // Only clickable while the labels show; the render loop turns pointer events on and off with them.
          className={`pointer-events-none absolute top-0 left-0 rounded-full px-3.5 py-1.5 text-sm font-medium opacity-0 shadow-md ring-1 transition-colors ${onSelect ? 'cursor-pointer hover:bg-white hover:text-neutral-900 hover:ring-neon/60' : ''} ${
            markFocused && focus?.configurator === labeled.id && slot.key === focus.slot
              ? 'bg-white text-neutral-900 ring-2 ring-neon'
              : 'bg-white/85 text-neutral-700 ring-black/5'
          }`}
        >
          {slot.name}
        </button>
      ))}
      {state !== 'ready' && (
        <div className="absolute inset-0 flex items-center justify-center text-sm text-neutral-500">
          {state === 'loading' ? <PreviewSpinner /> : 'The 3D preview could not be loaded.'}
        </div>
      )}
    </div>
  )
}
