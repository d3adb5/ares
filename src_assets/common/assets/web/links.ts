// Ares has no Pages site: the website is the repository, the docs are read on GitHub.
export const aresWebsite = 'https://github.com/d3adb5/ares'
export const aresDocs = {
  gettingStarted: docs('getting_started.md'),
  prelogin: docs('getting_started.md#before-anyone-logs-in-experimental'),
  serverCommands: docs('configuration.md#server_cmd'),
  troubleshooting: docs('troubleshooting.md'),
  appExamples: docs('app_examples.md'),
  clientPermissions: docs('api.md#get-apihestiav1clientpermissions'),
  displayMode: docs('app_examples.md#changing-resolution-and-refresh-rate'),
  preparationCommands: docs('app_examples.md#prep-commands'),
}

function docs(page: string): string {
  return `https://github.com/d3adb5/ares/blob/master/docs/${page}`
}

export const hestiaProject = 'https://github.com/Open-Pantheon/hestia'
