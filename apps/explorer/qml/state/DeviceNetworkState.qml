import QtQuick 2.15

// Device enumeration and block-device operations are native. Network mount
// probing is also routed through the typed native filesystem API.
QtObject {
    id: deviceNet

    property QtObject app
    property var deviceModel: app ? app.nativeAppState.deviceModel : []
    property var autoMountDeviceIds: []
    property string autoMountDeviceIdsJson: app ? app.nativeAppState.autoMountDeviceIdsJson : "[]"
    property string deviceOperationPath: app ? app.nativeAppState.deviceOperationPath : ""
    property string deviceOperationType: app ? app.nativeAppState.deviceOperationType : ""
    property string deviceOperationTargetMountPath: app ? app.nativeAppState.deviceOperationTargetMountPath : ""
    property bool deviceOperationOpenAfterMount: app ? app.nativeAppState.deviceOperationOpenAfterMount : false
    property string lastUnmountedMountPath: app ? app.nativeAppState.lastUnmountedMountPath : ""
    property string deviceError: app ? app.nativeAppState.deviceError : ""
    property bool networkConnectVisible: false
    property string networkAddress: ""
    property string networkError: ""
    property bool networkConnecting: false

    function showNetworkConnectDialog() {
        networkError = ""
        if (!networkAddress) networkAddress = "smb://"
        networkConnectVisible = true
    }
    function hideNetworkConnectDialog() {
        if (!networkConnecting) {
            networkConnectVisible = false
            networkError = ""
        }
    }
    function normalizedNetworkAddress() {
        return app && app.nativeAppState ? app.nativeAppState.normalizedNetworkAddress(networkAddress) : ""
    }
    function openNetworkBrowser() {
        if (app) app.requestNetworkMountProbe(app.networkRootPath)
    }
    function connectToNetwork() {
        if (networkConnecting || !app || !app.nativeAppState) return
        if (app.nativeAppState.connectToNetwork(networkAddress) !== 0) {
            networkError = ""
            networkConnecting = true
        }
    }
    function loadSavedAutoMounts() {
        try {
            var parsed = JSON.parse(autoMountDeviceIdsJson || "[]")
            autoMountDeviceIds = Array.isArray(parsed) ? parsed : []
        } catch (error) {
            autoMountDeviceIds = []
        }
    }
    function saveAutoMounts() {}
    function isDeviceAutoMount(deviceId) {
        return autoMountDeviceIds.indexOf(deviceId) !== -1
    }
    function setDeviceAutoMount(deviceId, enabled) {
        if (app && app.nativeAppState) app.nativeAppState.toggleDeviceAutoMount(deviceId, enabled)
    }
    function toggleDeviceAutoMount(deviceId) {
        if (app && app.nativeAppState)
            app.nativeAppState.toggleDeviceAutoMount(deviceId, !isDeviceAutoMount(deviceId))
    }
    function syncDeviceAutoMountFlags() {}
    function replaceDeviceModel(items) {}
    function refreshDevices() { if (app && app.nativeAppState) app.nativeAppState.refreshDevices() }
    function scheduleStartupDeviceRefresh() { refreshDevices() }
    function ensureAutoMountDevices() { if (app && app.nativeAppState) app.nativeAppState.ensureAutoMountDevices() }
    function requestMountDevice(path, fromAutoMount, openAfterMount) {
        return app && app.nativeAppState ? app.nativeAppState.requestMountDevice(path, fromAutoMount, openAfterMount) : 0
    }
    function requestUnmountDevice(path, mountPath) {
        return app && app.nativeAppState ? app.nativeAppState.requestUnmountDevice(path, mountPath) : 0
    }
    function requestRemountDevice(path, mountPath, openAfterMount) {
        return app && app.nativeAppState ? app.nativeAppState.requestRemountDevice(path, mountPath, openAfterMount) : 0
    }
    function syncDeviceBusyFlags() {}

    property Connections networkConnections: Connections {
        target: deviceNet.app ? deviceNet.app.nativeAppState : null
        function onNetworkConnectRequested() {
            deviceNet.showNetworkConnectDialog()
        }
        function onNetworkBrowseRequested() {
            deviceNet.app.navigateTo(deviceNet.app.networkRootPath)
        }
        function onNetworkMountFinished(ok, error) {
            deviceNet.networkConnecting = false
            if (ok)
                deviceNet.networkConnectVisible = false
            else
                deviceNet.networkError = error || "Não foi possível conectar ao servidor."
        }
    }
}
