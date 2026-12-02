<script setup lang="ts">
import PortalLink from './PortalLink.vue'
import { hestiaProject } from './links'

const clients = [
  { platform: 'Linux', name: 'Hestia', icon: 'fa-brands fa-linux', iconAccent: 'ares-icon-amber', href: hestiaProject },
  { platform: 'Windows', name: 'Hestia', icon: 'fa-brands fa-windows', href: hestiaProject },
  { platform: 'macOS', name: 'Hestia', icon: 'fa-brands fa-apple', iconAccent: 'ares-icon-neutral', href: hestiaProject },
  { platform: 'Android', name: 'Hestia', icon: 'fa-brands fa-android', iconAccent: 'ares-icon-green', href: hestiaProject },
  { platform: 'Android', name: 'Athena', icon: 'fa-solid fa-mobile-screen-button', iconAccent: 'ares-icon-teal', href: 'https://github.com/d3adb5/athena' },
  { platform: 'iOS / tvOS', name: 'Moonlight', icon: 'fa-solid fa-moon', iconAccent: 'ares-icon-violet', href: 'https://apps.apple.com/us/app/moonlight-game-streaming/id1000551566' },
]
</script>

<template>
  <section class="portal-panel" aria-labelledby="clients-heading">
    <h2 id="clients-heading" class="portal-heading">
      <i class="fa-solid fa-gamepad ares-icon-rose" aria-hidden="true"></i>
      {{ $t('dashboard.client_downloads') }}
    </h2>
    <ul class="portal-grid client-grid">
      <li v-for="{ platform, icon, iconAccent, name, href } of clients" :key="`${name}-${platform}`">
        <PortalLink :href="href" :icon="icon" :icon-accent="iconAccent" :label="name" :detail="platform" />
      </li>
    </ul>
    <div class="client-more">
      <a href="https://moonlight-stream.org/" target="_blank" rel="noopener noreferrer">
        {{ $t('client_card.more_moonlight_clients') }}
      </a>
    </div>
  </section>
</template>

<style scoped>
.client-grid {
  grid-template-columns: repeat(auto-fit, minmax(min(100%, 12.5rem), 1fr));
}

.client-more {
  display: flex;
  justify-content: flex-end;
  align-items: baseline;
  flex-wrap: wrap;
  gap: .4rem 1rem;
  margin-top: 1rem;
  color: var(--bs-secondary-color);
  font-size: .875rem;
}

.client-more a {
  font-weight: 600;
  text-underline-offset: .18em;
}
</style>
