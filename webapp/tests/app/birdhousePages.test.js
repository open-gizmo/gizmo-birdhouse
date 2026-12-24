import { beforeEach, describe, expect, it, vi } from 'vitest';
import { readBody, setResponseStatus } from 'h3';
import { mountSuspended, registerEndpoint } from '@nuxt/test-utils/runtime';
import VisitsPage from '~/pages/visits.vue';
import DevicePage from '~/pages/device.vue';
import { loadVisits, removeAllVisits, removeVisit, VISITS_PAGE_SIZE } from '~/composables/useBirdhouse.js';
import { buildVisitPhotoUrl } from '~/composables/useDeviceApi.js';
import { buildVisitFileName, formatVisitTime } from '~/composables/useUtils.js';
import { useGlobalStore } from '~/composables/stores/useGlobalStore.js';

// Remember the dialogs instead of showing them (the tests check what they say, and confirm them)
const shownDialogs = vi.hoisted(() => []);
const confirmDialogs = vi.hoisted(() => []);
vi.mock('@brumaombra/ui-vintage/message-dialog', () => ({
    showMessageDialog: dialog => shownDialogs.push(dialog)
}));
vi.mock('@brumaombra/ui-vintage/confirm-dialog', () => ({
    showConfirmDialog: dialog => confirmDialogs.push(dialog)
}));

// Details of the device, as GET /api/device answers them (the device card of the gizmo-common layer reads them)
const deviceDetails = {
    name: 'Gizmo Birdhouse',
    version: 'v1.0.0',
    uptimeSeconds: 93784,
    freeHeap: 187432,
    ssid: 'Home',
    accessPointActive: false,
    ip: '192.168.1.42',
    hostname: 'gizmo-birdhouse.local',
    signalQuality: 74
};

// Visits on the card, newest first, as GET /api/visits answers them (the 2nd has no time: the clock wasn't set)
const makeVisits = (count, firstId = 1) => Array.from({ length: count }, (_, index) => ({
    id: firstId + count - 1 - index,
    timestamp: index === 1 ? null : 1763721600 - index * 3600,
    sizeBytes: 150000
}));

// The device: its status, its visits, and what the app sent
let status;
let visits;
let deletedIds;
let visitQueries;
let isDeviceLost;

// Answer with the error of the firmware, instead of the data
const answerError = ({ event, statusCode, errorId }) => {
    setResponseStatus(event, statusCode);
    return { errorId, errorMessage: errorId, data: null };
};

// Answer like the device
const registerDeviceEndpoints = () => {
    registerEndpoint('/api/device', () => ({ errorId: null, errorMessage: null, data: deviceDetails }));
    registerEndpoint('/api/status', event => isDeviceLost ? answerError({ event, statusCode: 500, errorId: 'lost' }) : { errorId: null, errorMessage: null, data: status });
    registerEndpoint('/api/visits', event => {
        const query = Object.fromEntries(new URL(event.node.req.url, 'http://device').searchParams);
        visitQueries.push(query);
        if (isDeviceLost) return answerError({ event, statusCode: 500, errorId: 'lost' });
        const offset = query.before ? visits.filter(visit => visit.id >= Number(query.before)).length : 0;
        const limit = Number(query.limit);
        return { errorId: null, errorMessage: null, data: { total: visits.length, offset, visits: visits.slice(offset, offset + limit) } };
    });
    registerEndpoint('/api/visits/delete', {
        method: 'POST',
        handler: async event => {
            const body = await readBody(event);
            if (!visits.some(visit => visit.id === body.id)) return answerError({ event, statusCode: 404, errorId: 'visit_not_found' });
            deletedIds.push(body.id);
            visits = visits.filter(visit => visit.id !== body.id);
            return { errorId: null, errorMessage: null, data: null };
        }
    });
    registerEndpoint('/api/visits/delete-all', {
        method: 'POST',
        handler: () => {
            visits = [];
            return { errorId: null, errorMessage: null, data: null };
        }
    });
};

// Start each test from an app that has read nothing yet, and a birdhouse with three visits
beforeEach(() => {
    status = {
        detection: { enabled: true, active: true, motionPercent: 1 },
        storage: { available: true, totalBytes: 32 * 1024 ** 3, usedBytes: 1.5 * 1024 ** 3 },
        visitCount: 3,
        lastVisit: { id: 3, timestamp: 1763721600, sizeBytes: 150000 },
        clockSet: true
    };
    visits = makeVisits(3);
    deletedIds = [];
    visitQueries = [];
    isDeviceLost = false;
    shownDialogs.length = 0;
    confirmDialogs.length = 0;
    const globalStore = useGlobalStore();
    Object.assign(globalStore.value, {
        status: null,
        visits: [],
        hasMoreVisits: false,
        visitTotal: 0,
        visitsLoaded: false,
        visitsLoadFailed: false
    });
    vi.spyOn(console, 'error').mockImplementation(() => {});
    registerDeviceEndpoints();
});

// Helpers of the visits: the photo address, the file name and the time
describe('visit helpers', () => {
    // The small picture and the photo come from the same route
    it('builds the photo addresses', () => {
        const visit = { id: 12, timestamp: 1763721600, sizeBytes: 150000 };
        expect(buildVisitPhotoUrl({ visit })).toBe('/api/visits/photo?id=12&v=1763721600');
        expect(buildVisitPhotoUrl({ visit, isThumbnail: true })).toBe('/api/visits/photo?id=12&thumbnail=1&v=1763721600');
    });

    // The browser keeps a photo for a year: with another card in the birdhouse, visit 12 used to show the photo of the old one
    it('gives two visits with the same number their own address', () => {
        const firstUrl = buildVisitPhotoUrl({ visit: { id: 12, timestamp: null, sizeBytes: 150000 } });
        const secondUrl = buildVisitPhotoUrl({ visit: { id: 12, timestamp: null, sizeBytes: 98000 } });
        expect(firstUrl).not.toBe(secondUrl);
    });

    // A saved photo is named by its number and its time, or its number alone
    it('names the saved photos', () => {
        expect(buildVisitFileName({ id: 4, timestamp: null })).toBe('visit-4.jpg');
        expect(buildVisitFileName({ id: 4, timestamp: 1763721600 })).toMatch(/^visit-4-\d{4}-\d{2}-\d{2}-\d{2}-\d{2}\.jpg$/);
    });

    // A visit without a time has no date to show
    it('formats the time of a visit', () => {
        expect(formatVisitTime({ timestamp: null, locale: 'en' })).toBe('');
        expect(formatVisitTime({ timestamp: 1763721600, locale: 'en' })).toContain('2025');
    });
});

// Reading the visits: pages of the firmware, newest first
describe('loadVisits', () => {
    // The first page comes with the status, and the next one goes on from it
    it('reads the visits page by page', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE + 2);
        await loadVisits();
        const globalStore = useGlobalStore();
        expect(globalStore.value.visits).toHaveLength(VISITS_PAGE_SIZE);
        expect(globalStore.value.visitTotal).toBe(VISITS_PAGE_SIZE + 2);
        expect(globalStore.value.status.detection.active).toBe(true);
        await loadVisits({ more: true });
        expect(globalStore.value.visits).toHaveLength(VISITS_PAGE_SIZE + 2);
        expect(visitQueries.map(query => query.before)).toEqual([undefined, '3']);
        expect(globalStore.value.hasMoreVisits).toBe(false);
    });

    // Deleting visits used to move the next page down, so it skipped as many visits
    it('skips no visit after some are deleted', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE + 4);
        await loadVisits();

        // Delete one here, and one from another phone
        await removeVisit(VISITS_PAGE_SIZE + 4);
        visits = visits.filter(visit => visit.id !== VISITS_PAGE_SIZE + 2);
        await loadVisits({ more: true });
        expect(useGlobalStore().value.visits.map(visit => visit.id).slice(-4)).toEqual([4, 3, 2, 1]);
        expect(useGlobalStore().value.hasMoreVisits).toBe(false);
    });

    // Coming back to the page adds the new visits on top, and keeps the older ones already loaded
    it('keeps the older visits when it reads the new ones', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE * 2 + 5);
        await loadVisits();
        await loadVisits({ more: true });
        visits = makeVisits(VISITS_PAGE_SIZE * 2 + 7);
        await loadVisits();
        const { visits: shownVisits, hasMoreVisits } = useGlobalStore().value;
        expect(shownVisits.map(visit => visit.id)).toEqual(visits.slice(0, VISITS_PAGE_SIZE * 2 + 2).map(visit => visit.id));
        expect(hasMoreVisits).toBe(true);
    });

    // After many new visits, the list starts again instead of hiding the ones in between
    it('starts again when the new visits do not reach the ones shown', async () => {
        await loadVisits();
        visits = makeVisits(VISITS_PAGE_SIZE + 20);
        await loadVisits();
        const globalStore = useGlobalStore();
        expect(globalStore.value.visits).toHaveLength(VISITS_PAGE_SIZE);
        expect(globalStore.value.hasMoreVisits).toBe(true);
    });

    // A visit deleted from another phone doesn't stay in the list
    it('forgets the visits that went away', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE + 3);
        await loadVisits();
        await loadVisits({ more: true });
        visits = visits.filter(visit => visit.id !== 1);
        await loadVisits();
        await loadVisits({ more: true });
        expect(useGlobalStore().value.visits.map(visit => visit.id)).toEqual(visits.map(visit => visit.id));
    });

    // A bird that comes by while reading moves the pages by one: the visit at the edge isn't shown twice
    it('never shows a visit twice', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE + 2);
        await loadVisits();
        visits = makeVisits(VISITS_PAGE_SIZE + 3);
        await loadVisits({ more: true });
        const ids = useGlobalStore().value.visits.map(visit => visit.id);
        expect(new Set(ids).size).toBe(ids.length);
    });

    // A removed visit leaves the list, and the status follows
    it('removes a visit', async () => {
        await loadVisits();
        await removeVisit(3);
        const globalStore = useGlobalStore();
        expect(deletedIds).toEqual([3]);
        expect(globalStore.value.visits.map(visit => visit.id)).toEqual([2, 1]);
        expect(globalStore.value.status.visitCount).toBe(2);
        expect(globalStore.value.status.lastVisit.id).toBe(2);
    });

    // A visit deleted from another phone used to fail with an error, and to stay in the list
    it('takes out a visit that is already gone', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE * 2 + 5);
        await loadVisits();
        await loadVisits({ more: true });
        visits = visits.filter(visit => visit.id !== 10);

        // Read the new count, then delete the visit still shown
        await loadVisits();
        await removeVisit(10);
        const globalStore = useGlobalStore();
        expect(globalStore.value.visits.some(visit => visit.id === 10)).toBe(false);
        expect(globalStore.value.visitTotal).toBe(visits.length);
    });

    // Deleting every visit shown used to say "No visits yet", with more of them on the card
    it('reads the next visits once the ones shown are deleted', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE + 2);
        await loadVisits();
        for (const visit of [...useGlobalStore().value.visits]) {
            await removeVisit(visit.id);
        }
        const globalStore = useGlobalStore();
        expect(globalStore.value.visits.map(visit => visit.id)).toEqual([2, 1]);
        expect(globalStore.value.status.lastVisit).not.toBeNull();
    });

    // The visits are deleted by the time the status is read again: a failure there used to read as a failed deletion
    it('empties the list even when the device does not answer after it', async () => {
        await loadVisits();
        isDeviceLost = true;
        await removeAllVisits();
        const globalStore = useGlobalStore();
        expect(globalStore.value.visits).toEqual([]);
        expect(globalStore.value.status).toMatchObject({ visitCount: 0, lastVisit: null });
    });
});

// Visits page: the status of the birdhouse and the visits
describe('visits page', () => {
    // The status, and a small picture for each visit
    it('shows the status and the visits', async () => {
        const wrapper = await mountSuspended(VisitsPage);
        await vi.waitFor(() => expect(wrapper.findAll('li img')).toHaveLength(3));
        expect(wrapper.text()).toContain('Watching');
        expect(wrapper.text()).toContain('1.5 GB of 32.0 GB used');
        expect(wrapper.text()).toContain('3 visits on the card.');
        expect(wrapper.text()).toContain('Visit 2, time unknown');
        expect(wrapper.find('li img').attributes('src')).toBe('/api/visits/photo?id=3&thumbnail=1&v=1763721600');
        expect(wrapper.findAll('li img')[1].attributes('alt')).toBe('Visit 2, time unknown');
        expect(wrapper.text()).toContain('Delete all visits');
    });

    // Without a card, the page says why there are no visits
    it('explains a missing card', async () => {
        status.storage = { available: false, totalBytes: 0, usedBytes: 0 };
        visits = [];
        const wrapper = await mountSuspended(VisitsPage);
        await vi.waitFor(() => expect(wrapper.text()).toContain('No microSD card'));
        expect(wrapper.text()).toContain('No card');
        expect(wrapper.text()).not.toContain('Delete all visits');
    });

    // A card that can't save photos used to look like a birdhouse where no bird comes by
    it('says when the last photo was not saved', async () => {
        status.storage.saveFailed = true;
        const wrapper = await mountSuspended(VisitsPage);
        await vi.waitFor(() => expect(wrapper.text()).toContain('The last photo wasn\'t saved'));
        expect(wrapper.findAll('li img')).toHaveLength(3);
    });

    // A phone keeps the page open in the background: coming back used to show the visits of days before
    it('reads the visits again when the user comes back', async () => {
        const wrapper = await mountSuspended(VisitsPage);
        await vi.waitFor(() => expect(wrapper.findAll('li img')).toHaveLength(3));
        visits = makeVisits(4);
        document.dispatchEvent(new Event('visibilitychange'));
        await vi.waitFor(() => expect(wrapper.findAll('li img')).toHaveLength(4));

        // Expect no error, and the same visits, when the device doesn't answer
        isDeviceLost = true;
        const readCount = visitQueries.length;
        document.dispatchEvent(new Event('visibilitychange'));
        await vi.waitFor(() => expect(visitQueries.length).toBeGreaterThan(readCount));
        expect(wrapper.findAll('li img')).toHaveLength(4);
        expect(shownDialogs).toHaveLength(0);
        wrapper.unmount();
    });

    // A birdhouse with no visits yet says what will happen
    it('explains an empty birdhouse', async () => {
        visits = [];
        status.visitCount = 0;
        status.lastVisit = null;
        const wrapper = await mountSuspended(VisitsPage);
        await vi.waitFor(() => expect(wrapper.text()).toContain('No visits yet'));
        expect(wrapper.text()).toContain('None yet');
    });

    // A switched-off detection reads as off, and a clock that isn't set is explained
    it('shows a switched-off detection and an unset clock', async () => {
        status.detection = { enabled: false, active: false, motionPercent: 0 };
        status.clockSet = false;
        const wrapper = await mountSuspended(VisitsPage);
        await vi.waitFor(() => expect(wrapper.text()).toContain('Off'));
        expect(wrapper.text()).toContain('new visits have no date');
    });

    // Only older visits load with the button
    it('offers the older visits', async () => {
        visits = makeVisits(VISITS_PAGE_SIZE + 1);
        const wrapper = await mountSuspended(VisitsPage);
        await vi.waitFor(() => expect(wrapper.text()).toContain('Show older visits'));
    });
});

// Device page: the device card of the layer, with the reset of the birdhouse
describe('device page', () => {
    // The reset joins the destructive rows of the card
    it('offers to reset the saved settings', async () => {
        const wrapper = await mountSuspended(DevicePage);
        await vi.waitFor(() => expect(wrapper.text()).toContain('Forget network'));
        expect(wrapper.text()).toContain('Reset saved settings');
    });
});
