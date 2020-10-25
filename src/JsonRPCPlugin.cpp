//##########################################################################
//#                                                                        #
//#                CLOUDCOMPARE PLUGIN: JsonRPCPlugin                      #
//#                                                                        #
//#  This program is free software; you can redistribute it and/or modify  #
//#  it under the terms of the GNU General Public License as published by  #
//#  the Free Software Foundation; version 2 of the License.               #
//#                                                                        #
//#  This program is distributed in the hope that it will be useful,       #
//#  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
//#  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         #
//#  GNU General Public License for more details.                          #
//#                                                                        #
//#                             COPYRIGHT: XXX                             #
//#                                                                        #
//##########################################################################

// First:
//	Replace all occurrences of 'ExamplePlugin' by your own plugin class name in this file.
//	This includes the resource path to info.json in the constructor.

// Second:
//	Open ExamplePlugin.qrc, change the "prefix" and the icon filename for your plugin.
//	Change the name of the file to <yourPluginName>.qrc

// Third:
//	Open the info.json file and fill in the information about the plugin.
//	 "type" should be one of: "Standard", "GL", or "I/O" (required)
//	 "name" is the name of the plugin (required)
//	 "icon" is the Qt resource path to the plugin's icon (from the .qrc file)
//	 "description" is used as a tootip if the plugin has actions and is displayed in the plugin dialog
//	 "authors", "maintainers", and "references" show up in the plugin dialog as well

#include <QtGui>

#include "JsonRPCPlugin.h"
#include "ccGLWindow.h"
#include "ccMainAppInterface.h"
#include "FileIOFilter.h"
#include "ccGenericPointCloud.h"


// Default constructor:
//	- pass the Qt resource path to the info.json file (from <yourPluginName>.qrc file) 
//  - constructor should mainly be used to initialize actions and other members
JsonRPCPlugin::JsonRPCPlugin( QObject *parent )
	: QObject( parent )
	, ccStdPluginInterface( ":/CC/plugin/JsonRPCPlugin/info.json" )
{
    qDebug() << "JsonRPCPlugin::JsonRPCPlugin";

    connect(&rpc_server, &JsonRPCServer::execute, this, &JsonRPCPlugin::execute);
}


// This method should enable or disable your plugin actions
// depending on the currently selected entities ('selectedEntities').
void JsonRPCPlugin::onNewSelection( const ccHObject::Container &selectedEntities )
{
    qDebug() << "JsonRPCPlugin::onNewSelection";
	if ( m_action == nullptr )
	{
		return;
	}
	
	// If you need to check for a specific type of object, you can use the methods
	// in ccHObjectCaster.h or loop and check the objects' classIDs like this:
	//
	//	for ( ccHObject *object : selectedEntities )
	//	{
	//		if ( object->getClassID() == CC_TYPES::VIEWPORT_2D_OBJECT )
	//		{
	//			// ... do something with the viewports
	//		}
	//	}
	
	// For example - only enable our action if something is selected.
    m_action->setEnabled(true);
}

// This method returns all the 'actions' your plugin can perform.
// getActions() will be called only once, when plugin is loaded.
QList<QAction *> JsonRPCPlugin::getActions()
{
    qDebug() << "JsonRPCPlugin::getActions";

	// default action (if it has not been already created, this is the moment to do it)
	if ( !m_action )
	{
		// Here we use the default plugin name, description, and icon,
		// but each action should have its own.
		m_action = new QAction( getName(), this );
		m_action->setToolTip( getDescription() );
        m_action->setIcon( getIcon() );
        m_action->setCheckable(true);
        m_action->setChecked(false);

		// Connect appropriate signal
        connect( m_action, &QAction::triggered, this, &JsonRPCPlugin::triggered);
	}

    return { m_action };
}

void JsonRPCPlugin::triggered(bool checked)
{
    qDebug() << "JsonRPCPlugin::triggered " << checked;

    if(checked) {
        rpc_server.listen(6001);
    } else {
        rpc_server.close();
    }
}

JsonRPCResult JsonRPCPlugin::execute(QString method, QMap<QString, QVariant> params)
{
    qDebug() << method << params;
    if(m_app == nullptr) {
        return JsonRPCResult();
    }

    JsonRPCResult result;
    bool need_redraw = false;
    if(method == "open") {
        QString filename = params["filename"].toString();
        // code copied from MainWindow::addToDB()
        //to use the same 'global shift' for multiple files
        CCVector3d loadCoordinatesShift(0,0,0);
        bool loadCoordinatesTransEnabled = false;

        FileIOFilter::LoadParameters parameters;
        {
            parameters.alwaysDisplayLoadDialog = true;
            parameters.shiftHandlingMode = ccGlobalShiftManager::DIALOG_IF_NECESSARY;
            parameters.coordinatesShift = &loadCoordinatesShift;
            parameters.coordinatesShiftEnabled = &loadCoordinatesTransEnabled;
            parameters.parentWidget = m_app->getActiveGLWindow();
        }

        if(params.contains("silent")) {
            parameters.alwaysDisplayLoadDialog = false;
        }
        CC_FILE_ERROR res = CC_FERR_NO_ERROR;
        ccHObject* newGroup = FileIOFilter::LoadFromFile(filename, parameters, res, params["filter"].toString());

        if(newGroup) {
            //disable the normals on all loaded clouds!
            ccHObject::Container clouds;
            newGroup->filterChildren(clouds, true, CC_TYPES::POINT_CLOUD);
            for (ccHObject* cloud : clouds) {
                if (cloud)  {
                    static_cast<ccGenericPointCloud*>(cloud)->showNormals(false);
                }
            }

            // apply matrix if possible
            QList<QVariant> transformation = params["transformation"].toList();
            if(transformation.size() == 4*4) {
                std::vector<double> values(4*4);
                bool success;
                for(unsigned i; i < 4*4; ++i) {
                    double d = transformation[i].toDouble(&success);
                    qDebug() << transformation[i].toString() << transformation[i].toDouble();
                    if(!success) {
                        break;
                    }
                    values[((i%4)*4)+(i/4)] = d;
                }
                if(success) {
                    ccGLMatrix mat = ccGLMatrix(values.data());
                    qDebug() << "apply matrix: " << mat.toString();
                    newGroup->setGLTransformation(mat);
                }
            }

            m_app->addToDB(newGroup);
            need_redraw = true;
            result = JsonRPCResult::success(0);
        } else {
            result = JsonRPCResult::error(1, "cancelled by user");
        }
    } else if(method == "clear") {

        // remove everything below root
        auto root = m_app->dbRootObject();
        ccHObject* child;
        while((child = root->getChild(0)) != nullptr) {
            m_app->removeFromDB(child, true);
        }
        need_redraw = true;
        result = JsonRPCResult::success(0);
    }
    // redraw
    if(need_redraw) {
        ccGLWindow* win = m_app->getActiveGLWindow();
        if (win)
            win->redraw();
    }

    return result;
}
