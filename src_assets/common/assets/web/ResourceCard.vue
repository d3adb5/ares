<script setup lang="ts">
import PortalLink from './PortalLink.vue'
import { aresDocs } from './links'

const resources = [
  { label: 'resource_card.github_docs', icon: 'fa-solid fa-book-open', iconAccent: 'ares-icon-teal', href: aresDocs.gettingStarted },
  { label: 'navbar.troubleshoot', icon: 'fa-solid fa-life-ring', iconAccent: 'ares-icon-amber', href: aresDocs.troubleshooting },
  { label: 'resource_card.github_discussions', icon: 'fa-brands fa-github', iconAccent: 'ares-icon-violet', href: 'https://github.com/d3adb5/ares/discussions' },
]

const legal = [
  { label: 'resource_card.license', icon: 'fa-solid fa-scale-balanced', iconAccent: 'ares-icon-neutral', href: 'https://github.com/d3adb5/ares/blob/master/LICENSE' },
  { label: 'resource_card.third_party_notice', icon: 'fa-solid fa-file-lines', href: 'https://github.com/d3adb5/ares/blob/master/NOTICE' },
]
</script>

<template>
  <section class="portal-panel" aria-labelledby="resources-heading">
    <h2 id="resources-heading" class="portal-heading">
      <i class="fa-solid fa-compass ares-icon-amber" aria-hidden="true"></i>
      {{ $t('resource_card.resources') }}
    </h2>
    <ul class="portal-grid">
      <li v-for="{ label, icon, iconAccent, href } of resources" :key="label">
        <PortalLink :href="href" :icon="icon" :icon-accent="iconAccent" :label="$t(label)" />
      </li>
    </ul>
    <section class="portal-legal" aria-labelledby="legal-heading">
      <h3 id="legal-heading">{{ $t('resource_card.legal') }}</h3>
      <ul class="portal-grid">
        <li v-for="{ label, icon, iconAccent, href } of legal" :key="label">
          <PortalLink :href="href" :icon="icon" :icon-accent="iconAccent" :label="$t(label)" />
        </li>
      </ul>
    </section>
  </section>
</template>

<style scoped>
.portal-legal {
  margin-top: 1rem;
  padding-top: 1rem;
  border-top: 1px solid var(--ares-line);
}

.portal-legal h3 {
  margin-bottom: .65rem;
  font-size: .9rem;
  font-weight: 650;
}
</style>
