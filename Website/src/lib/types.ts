export type MarkColor = 'red' | 'orange' | 'yellow' | 'green' | 'cyan' | 'blue' | 'violet' | 'pink'

/** Bullets can be plain (no matching annotation) or color-matched to image annotations. */
export type BulletColor = MarkColor | 'neutral'

export type BulletKind = 'step' | 'note' | 'warning' | 'tip'

export type Difficulty = 'easy' | 'moderate' | 'difficult'

/** All annotation coordinates are normalized: x by image width, y by image height, r by image width. */
export type Annotation =
  | { id: string; type: 'circle'; color: MarkColor; cx: number; cy: number; r: number }
  | { id: string; type: 'rect'; color: MarkColor; x: number; y: number; w: number; h: number }
  | { id: string; type: 'arrow'; color: MarkColor; x1: number; y1: number; x2: number; y2: number }

export type AnnotationType = Annotation['type']

export interface StepImage {
  id: string
  src: string
  /** The same picture on the dark studio background, shown in dark mode. */
  darkSrc?: string
  width: number
  height: number
  annotations: Annotation[]
}

export interface Bullet {
  id: string
  kind: BulletKind
  color: BulletColor
  level: 0 | 1
  text: string
}

export interface Component {
  id: string
  kind: 'part' | 'tool'
  name: string
  quantity: number
  note: string
}

export interface StepPart {
  componentId: string
  quantity: number
}

/** Slot key → option ids; '*' stands for any option but 'open'. A condition holds if every slot listed matches. */
export type StepCondition = Record<string, string[]>

export interface Step {
  id: string
  title: string
  /** Shown only if one of these conditions holds for the reader's configuration. */
  when?: StepCondition[]
  images: StepImage[]
  bullets: Bullet[]
  parts: StepPart[]
}

export interface ConfigSlot {
  key: string
  name: string
  /** Turn of the slot about the vertical axis from the first slot, in degrees. */
  turn: number
  /** Option chosen until the reader picks another. Absent means open. */
  default?: string
}

export interface ConfigOption {
  id: string
  name: string
  description?: string
  /** Longer explainer shown in the option's info window. Paragraphs are separated by a blank line. */
  details?: string
  /** Takes two opposite slots at once. */
  pair?: boolean
  /** Can be chosen in more than one slot. */
  repeat?: boolean
  /** A grip. The lid has one grip, so choosing this removes any other grip. */
  grip?: boolean
  /** Slot keys this option may occupy. Absent means every slot of the configurator. */
  only?: string[]
  /** Direction the preview moves the option in from, in the model's frame (z up). */
  enter?: [number, number, number]
  /** Turn that locks the option once it is in, in degrees about the model's z axis through `center` [x, y]. */
  twist?: { angle: number; center: [number, number] }
  /** Picture of the option, and the same picture on the dark background. */
  image?: string
  imageDark?: string
}

export interface Configurator {
  id: string
  title: string
  description?: string
  /** Preview model (GLB) with a node for the bare part and one per option, in the first slot. */
  model?: string
  /** Starting camera direction of the preview, in degrees as in the guide's pictures. */
  view?: { az: number; el: number }
  slots: ConfigSlot[]
  options: ConfigOption[]
  pairs: { slots: string[]; turn: number }[]
}

/** A printable body. Shown when `when` is absent, or when that option is chosen in any slot. */
export interface PrintFile {
  id: string
  name: string
  /** The assembly guide that fits the part. */
  group: 'upper' | 'lower' | 'core' | 'lid' | 'final'
  when?: string
  note?: string
  /** How many to print. Absent means one. */
  copies?: number
  /** The part on its own, and the same picture on the dark background. */
  image?: string
  imageDark?: string
  step: string
  model: string
}

/** Slot key → chosen option id. */
export type BuildConfig = Record<string, string>

export interface Guide {
  id: string
  slug: string
  /** Version of the manual, e.g. "1.1". Changing it freezes the previous version. */
  version: string
  title: string
  product: string
  summary: string
  introduction: string
  difficulty: Difficulty
  duration: string
  coverImage: string
  /** Cover on the dark studio background, shown in dark mode. */
  coverImageDark?: string
  published: boolean
  components: Component[]
  steps: Step[]
  configurators?: Configurator[]
  /** Single configurator of versions frozen before guides could have several. */
  configurator?: Configurator
  /** STEP and 3MF files offered for download. */
  prints?: PrintFile[]
  createdAt?: string
  updatedAt?: string
  /** Set on frozen versions: when they were replaced by a newer version. */
  releasedAt?: string
}

export interface GuideSummary {
  id: string
  slug: string
  version: string
  /** Frozen earlier versions. */
  versions: string[]
  title: string
  product: string
  summary: string
  difficulty: Difficulty
  duration: string
  published: boolean
  coverImage: string
  coverImageDark?: string
  stepCount: number
  /** Downloadable print files; a guide with them is where a build starts. */
  printCount?: number
  updatedAt?: string
}

export interface GuideVersion {
  version: string
  current: boolean
  published: boolean
  updatedAt?: string
  releasedAt?: string
}
