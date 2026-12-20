import QtQuick
import Reviewnicorn.Core

// GitHub-rendered HTML (descriptions, comments) as selectable text. Links open in the browser.
RichText {
    pixelSize: 13
    onLinkActivated: (link) => Helpers.openUrl(link)
}
