// Replaces Emscripten's fd_sync (fsync), which makes a calling pthread wait until IndexedDB has stored the files.
// IndexedDB only finishes once the main thread returns to the browser, so both threads would hang
// if the main thread waits for a lock that the pthread holds (ex. in SQLite or PhysicsFS).
addToLibrary({
	fd_sync__async: false,
	fd_sync: (fd) => {
		const mount = SYSCALLS.getStreamFromFD(fd).node.mount;
		if (mount?.type === IDBFS) {
			IDBFS.queuePersist(mount); // stores the files soon, one sync at a time
		}
		return 0;
	},
});
