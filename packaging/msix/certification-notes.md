# Microsoft Store certification notes

Scalar is a native C++/Qt desktop whiteboard for handwritten notes, geometry,
PDF annotations, images, text and offline LaTeX rendering. It does not require
an account to use its editing features.

## Restricted capability: runFullTrust

The application uses the standard Win32 desktop process model and Qt Quick.
Full trust is required for native mouse/stylus input, opening and saving local
documents, clipboard integration, the Microsoft Edge WebView2 panel, and a
bundled Node.js process that renders LaTeX locally using MathJax. The Node.js
runtime and MathJax resources are included in the package. The application
does not require administrator privileges.

## Suggested evaluation

1. Launch Scalar and choose "Começar agora" to create a board.
2. Draw with the pen and try the ruler, compass and protractor.
3. Insert text and enable LaTeX to render an expression such as `$x^2$`.
4. Import a PDF through "Importar PDF" and draw annotations on a page.
5. Save and reopen a board; export it through "Arquivo" → "Exportar PDF".
6. Open the integrated browser and load a website. This feature uses the
   Microsoft Edge WebView2 Runtime and needs an internet connection.

The interface is in Brazilian Portuguese. "Sobre" → "Paleta de comandos"
lists the keyboard shortcuts. The optional Pix contribution dialog does not
unlock features or change access to the application.

## Local verification before certification

The package build validates the manifest with MakeAppx and checks required
runtime files. This does not replace installation tests under MSIX identity
or the Windows App Certification Kit. Verify local document persistence,
offline math, the WebView2 Runtime, and update behavior in an installed test
package or a Store flight before public release.
