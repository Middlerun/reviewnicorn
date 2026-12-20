import QtQuick
import QtQuick.Controls
import Reviewnicorn.Core

// GitHub-rendered HTML (descriptions, comments) as selectable text. A link to a picture opens it in the
// lightbox and a link to a pull request opens it here; other links, and "Open in browser" from the
// right-click menu, go to the browser.
RichText {
    id: root
    pixelSize: 13
    onLinkActivated: (link, image) => ApplicationWindow.window.followLink(link, image)
    onLinkMenuRequested: (link, image, x, y) => ApplicationWindow.window.showLinkMenu(root, link, image, x, y)
}
