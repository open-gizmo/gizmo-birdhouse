import { deleteAllVisits, deleteVisit, getSettings, getStatus, getVisits, saveSettings } from '~/composables/useDeviceApi.js';
import { useGlobalStore } from '~/composables/stores/useGlobalStore.js';

// Visits read per page
export const VISITS_PAGE_SIZE = 12;

// Read what the birdhouse is doing into the store
export const loadStatus = async () => {
    const globalStore = useGlobalStore();
    globalStore.value.status = await getStatus();
};

// Put the newest visits on top of the ones already shown, so a refresh keeps the older ones the user loaded
const mergeNewestVisits = ({ page, visits, hasMoreVisits }) => {
    const newestVisits = page.visits || [];
    const lastId = newestVisits.at(-1)?.id;
    const isMeeting = visits.some(visit => visit.id === lastId);
    const mergedVisits = [...newestVisits, ...visits.filter(visit => visit.id < lastId)];

    // Start again from the first page when there are visits in between, or when some went away meanwhile (deleted from another phone, or to make room)
    const isCountRight = hasMoreVisits ? mergedVisits.length < page.total : mergedVisits.length === page.total;
    if (!isMeeting || !isCountRight) {
        return { visits: newestVisits, hasMoreVisits: newestVisits.length < page.total };
    }

    // Return the whole list, which ends where it did
    return { visits: mergedVisits, hasMoreVisits };
};

// Read the newest visits, and the status with them
const loadNewestVisits = async () => {
    const globalStore = useGlobalStore();
    const [page] = await Promise.all([
        // Get the first page
        getVisits({ limit: VISITS_PAGE_SIZE }),

        // Get the status
        loadStatus()
    ]);

    // Show them, with the older ones already loaded
    const { visits, hasMoreVisits } = globalStore.value;
    Object.assign(globalStore.value, mergeNewestVisits({ page, visits, hasMoreVisits }));
    globalStore.value.visitTotal = page.total ?? 0;
};

// Read the visits after the last one shown (from its number, not its position: new visits move the positions, and deleted ones too)
const loadOlderVisits = async () => {
    const globalStore = useGlobalStore();
    const lastId = globalStore.value.visits.at(-1)?.id;
    const page = await getVisits({ before: lastId, limit: VISITS_PAGE_SIZE });

    // Leave the page out if the list changed meanwhile: it would no longer go on from there
    if (globalStore.value.visits.at(-1)?.id !== lastId) return;

    // Add the page
    const olderVisits = page.visits || [];
    globalStore.value.visits = [...globalStore.value.visits, ...olderVisits];
    globalStore.value.hasMoreVisits = page.offset + olderVisits.length < page.total;
    globalStore.value.visitTotal = page.total ?? 0;
};

// Read the first page of visits with the status (or the next page, with more)
export const loadVisits = async ({ more = false } = {}) => {
    const globalStore = useGlobalStore();

    try {
        // Read the page
        if (more && globalStore.value.visits.length > 0) {
            await loadOlderVisits();
        } else {
            await loadNewestVisits();
        }

        // Mark the visits as read
        globalStore.value.visitsLoaded = true;
        globalStore.value.visitsLoadFailed = false;
    } catch (error) {
        // Remember the failure, so the visits page offers to try again
        globalStore.value.visitsLoadFailed = true;
        throw error;
    }
};

// Remove a visit, and take it out of the list
export const removeVisit = async id => {
    const globalStore = useGlobalStore();
    let isAlreadyGone = false; // Deleted from another phone, or to make room

    // Delete it from the card (a visit that's already gone leaves the list all the same)
    try {
        await deleteVisit(id);
    } catch (error) {
        if (error?.response?._data?.errorId !== 'visit_not_found') throw error;
        isAlreadyGone = true;
    }

    // Take it out of the list and of the status
    globalStore.value.visits = globalStore.value.visits.filter(visit => visit.id !== id);
    globalStore.value.visitTotal = Math.max(0, globalStore.value.visitTotal - 1);
    if (globalStore.value.status) {
        globalStore.value.status.visitCount = globalStore.value.visitTotal;
        globalStore.value.status.lastVisit = globalStore.value.visits[0] ?? null;
    }

    // Read the visits again when none is left to show but there are more on the card, or when the card changed without this app (its count may be another). The visit is deleted by now, so a failure isn't one to show: an empty page offers to try again
    const isPageEmpty = globalStore.value.visits.length === 0 && globalStore.value.hasMoreVisits;
    if (isPageEmpty) globalStore.value.visitsLoaded = false;
    if (isPageEmpty || isAlreadyGone) {
        await loadVisits().catch(() => {});
    }
};

// Remove every visit, and empty the list
export const removeAllVisits = async () => {
    const globalStore = useGlobalStore();
    await deleteAllVisits();
    globalStore.value.visits = [];
    globalStore.value.hasMoreVisits = false;
    globalStore.value.visitTotal = 0;
    if (globalStore.value.status) {
        globalStore.value.status.visitCount = 0;
        globalStore.value.status.lastVisit = null;
    }

    // Read the space on the card again (the visits are deleted by now, so a failure here isn't one to show)
    await loadStatus().catch(() => {});
};

// Read the settings into the store, and remember a failure (so the camera page never saves the store defaults)
export const loadSettings = async () => {
    const globalStore = useGlobalStore();

    try {
        const settings = await getSettings();
        globalStore.value.settings = { ...globalStore.value.settings, ...settings };
        globalStore.value.settingsLoaded = true;
        globalStore.value.settingsLoadFailed = false;
    } catch (error) {
        globalStore.value.settingsLoadFailed = true;
        throw error;
    }
};

// Save the settings of the store, and keep what the device saved
export const storeSettings = async () => {
    const globalStore = useGlobalStore();
    const settings = await saveSettings(globalStore.value.settings);
    globalStore.value.settings = { ...globalStore.value.settings, ...settings };
};
