<script setup>
import { t } from '../../../i18n/index.js';
import { ASSISTANT_NAME } from '../../../voice/control.js';
import UiChip from '../../kit/UiChip.vue';
import UiCloseButton from '../../kit/UiCloseButton.vue';

// Captions, plan and result, as VoiceCardControls (src/voice/voiceCard.js)
// presents them. Captions update silently; the polite live region carries
// final replies and result titles only.
defineProps({ card: { type: Object, required: true } });
const emit = defineEmits(['dismiss']);
</script>

<template>
  <section id="omnisight-voice-card" class="omnisight-voice-card ui-scroll" :hidden="!card.visible" :data-busy="card.busy == null ? undefined : String(card.busy)" :aria-label="t('Voice assistant')">
        <div class="omnisight-voice-card-header">
          <span class="omnisight-voice-card-kicker">{{ t('VOICE') }}</span>
          <span id="omnisight-voice-card-phase" class="omnisight-voice-card-phase">{{ card.phase }}</span>
          <UiCloseButton id="omnisight-voice-card-dismiss" class="omnisight-voice-card-dismiss" :label="t('Dismiss voice card')" @click="emit('dismiss')" />
        </div>
        <p id="omnisight-voice-card-user" class="omnisight-voice-card-caption" data-role="user" :hidden="!card.user.visible"><span id="omnisight-voice-card-user-who" class="omnisight-voice-card-who">{{ card.user.label }}</span><span id="omnisight-voice-card-user-text" class="omnisight-voice-card-text">{{ card.user.text }}</span></p>
        <p id="omnisight-voice-card-pointer" class="omnisight-voice-card-pointer" :hidden="!card.pointer.visible"><span id="omnisight-voice-card-pointer-kind" class="omnisight-voice-card-who">{{ card.pointer.kind }}</span><span class="omnisight-voice-card-sr">: </span><span id="omnisight-voice-card-pointer-text" class="omnisight-voice-card-pointer-label">{{ card.pointer.text }}</span></p>
        <p id="omnisight-voice-card-assistant" class="omnisight-voice-card-caption" data-role="assistant" :hidden="!card.assistant.visible"><span class="omnisight-voice-card-who">{{ ASSISTANT_NAME }}</span><span id="omnisight-voice-card-assistant-text" class="omnisight-voice-card-text">{{ card.assistant.text }}</span></p>
        <ol id="omnisight-voice-card-plan" class="omnisight-voice-card-plan" :aria-label="t('Plan')" :hidden="card.steps.length === 0"><li v-for="(step, index) in card.steps" :key="step.key ?? index" class="omnisight-voice-card-step" :data-status="step.status"><span class="omnisight-voice-card-step-label">{{ step.label }}</span><span class="omnisight-voice-card-sr">{{ step.statusText ? `, ${step.statusText}` : '' }}</span><span v-if="step.detail" class="omnisight-voice-card-step-detail">{{ step.detail }}</span></li></ol>
        <div id="omnisight-voice-card-result" class="omnisight-voice-card-result" :hidden="!card.result.visible">
          <div id="omnisight-voice-card-result-title" class="omnisight-voice-card-result-title">{{ card.result.title }}</div>
          <div id="omnisight-voice-card-chips" class="omnisight-voice-card-chips" :hidden="card.result.chips.length === 0"><UiChip v-for="(chip, index) in card.result.chips" :key="index" class="omnisight-voice-card-chip" :data-tone="chip">{{ chip }}</UiChip></div>
          <ul id="omnisight-voice-card-lines" class="omnisight-voice-card-lines"><li v-for="(line, index) in card.result.lines" :key="index">{{ line }}</li></ul>
          <ol id="omnisight-voice-card-referents" class="omnisight-voice-card-referents" :aria-label="t('Referenced items')" :hidden="card.result.referents.length === 0"><li v-for="(ref, index) in card.result.referents" :key="index" :value="ref.n">{{ ref.label }}</li></ol>
          <details id="omnisight-voice-card-notes" class="omnisight-voice-card-notes" :hidden="card.result.notes.length === 0">
            <summary>{{ t('NOTES & SOURCES') }}</summary>
            <ul id="omnisight-voice-card-note-list" class="omnisight-voice-card-lines"><li v-for="(note, index) in card.result.notes" :key="index">{{ note }}</li></ul>
          </details>
        </div>
        <div id="omnisight-voice-card-live" class="omnisight-voice-card-sr" aria-live="polite" aria-atomic="true">{{ card.announce }}</div>
      </section>
</template>
