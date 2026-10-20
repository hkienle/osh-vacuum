# caznic build — assembly guides (build.caznic.xyz)
# Build: docker build -t caznic-build Website
# Run:   docker run -p 8080:8080 -e EDITOR_PASSWORD=… -v caznic-build-data:/app/data caznic-build

FROM node:22-alpine AS build
WORKDIR /build
COPY package.json package-lock.json ./
RUN npm ci
COPY . .
RUN npm run build

FROM node:22-alpine AS runner
WORKDIR /app
ENV NODE_ENV=production
ENV PORT=8080
ENV HOST=0.0.0.0
ENV DATA_DIR=/app/data

COPY package.json package-lock.json ./
RUN npm ci --omit=dev
COPY server ./server
COPY seed ./seed
COPY --from=build /build/dist ./dist

RUN mkdir -p /app/data && chown -R node:node /app
VOLUME /app/data
EXPOSE 8080
HEALTHCHECK --interval=30s --timeout=5s --start-period=10s --retries=3 \
  CMD wget -qO- http://127.0.0.1:8080/api/health || exit 1

USER node
CMD ["node", "server/index.mjs"]
